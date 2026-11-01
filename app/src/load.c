/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "load.h"

#include "board.h"
#include <zephyr/kernel.h>

#if BOARD_HAS_LOAD_OUTPUT || UNIT_TEST

#include "device_status.h"
#include "helper.h"
#include "leds.h"

#include <libresolar/drivers/power_switch.h>

#include <zephyr/logging/log.h>

#include <string.h>

LOG_MODULE_REGISTER(load, CONFIG_LOAD_LOG_LEVEL);

#define LOAD_CURRENT_MAX DT_PROP(LOAD_SWITCH_NODE, current_max)

#define PCB_LS_VOLTAGE_MAX    DT_PROP(DT_PATH(pcb), ls_voltage_max)
#define PCB_MOSFETS_TJ_MAX    DT_PROP(DT_PATH(pcb), mosfets_tj_max)
#define PCB_MOSFETS_TAU_JA    DT_PROP(DT_PATH(pcb), mosfets_tau_ja)
#define PCB_INTERNAL_TREF_MAX DT_PROP(DT_PATH(pcb), internal_tref_max)

static void switch_set(struct load_output *load, bool on);
static void short_circuit_callback(const struct device *dev, uint32_t events, void *user_data);

void load_init(struct load_output *load, struct power_port *port, const struct device *sw,
               int led_pos)
{
    memset(load, 0, sizeof(*load));

    load->port = port;
    load->power_switch = sw;
    load->led = led_pos;
    load->state = LOAD_STATE_OFF;

    if (!device_is_ready(load->power_switch)) {
        LOG_ERR("Power switch %s not ready", load->power_switch->name);
    }
    else {
        // not supported by all switches, so the return value is ignored
        power_switch_set_callback(load->power_switch, POWER_SWITCH_EVENT_FAULT,
                                  short_circuit_callback, load);
    }

    switch_set(load, false);
    load->junction_temperature = 25; // starting point: 25°C

    load->oc_recovery_delay = CONFIG_LOAD_OC_RECOVERY_DELAY;
    load->lvd_recovery_delay = CONFIG_LOAD_LVD_RECOVERY_DELAY;

    load->ov_hysteresis = 0.3;

    load->enable = true; // switch on in next control() call if everything is fine
}

// this function is called more often than the state machine
void load_control(struct load_output *load)
{
    if (load->state == LOAD_STATE_ON) {

        // junction temperature calculation model for overcurrent detection
        load->junction_temperature =
            load->junction_temperature
            + (dev_stat.internal_temp - load->junction_temperature
               + load->port->current * load->port->current / (LOAD_CURRENT_MAX * LOAD_CURRENT_MAX)
                     * (PCB_MOSFETS_TJ_MAX - PCB_INTERNAL_TREF_MAX))
                  / (PCB_MOSFETS_TAU_JA * CONFIG_CONTROL_FREQUENCY);

        if (load->junction_temperature > PCB_MOSFETS_TJ_MAX
            || load->port->current > LOAD_CURRENT_MAX * 2)
        {
            flags_set(&load->error_flags, ERR_LOAD_OVERCURRENT);
            load->oc_timestamp = uptime();
        }

        if (power_switch_power_good(load->power_switch) == 0) {
            flags_set(&load->error_flags, ERR_LOAD_OVERCURRENT);
            load->oc_timestamp = uptime();
        }

        // negative margin means sourcing current from bus is allowed
        if (load->port->bus->src_current_margin > -0.1F) {
            flags_set(&load->error_flags, ERR_LOAD_BUS_SRC_CURRENT);
        }

        if (load->port->bus->voltage
            < dc_bus_src_control_voltage(load->port->bus, load->disconnect_voltage))
        {
            flags_set(&load->error_flags, ERR_LOAD_SHEDDING);
            load->lvd_timestamp = uptime();
        }

        // long-term overvoltage (overvoltage transients are detected as an ADC alert and switch
        // off the solar input instead of the load output)
        if (load->port->bus->voltage > dc_bus_series_voltage(load->port->bus, load->overvoltage)
            || load->port->bus->voltage > PCB_LS_VOLTAGE_MAX)
        {
            load->ov_debounce_counter++;
            if (load->ov_debounce_counter > CONFIG_CONTROL_FREQUENCY) {
                // waited 1s before setting the flag
                flags_set(&load->error_flags, ERR_LOAD_OVERVOLTAGE);
            }
        }
        else {
            load->ov_debounce_counter = 0;
        }

        if (load->error_flags) {
            load_stop(load, 0);
        }

        if (load->enable == false) {
            switch_set(load, false);
            load->state = LOAD_STATE_OFF;
        }
    }
    else {
        // load is off: check if errors are resolved and if load can be switched on

        if (flags_check(&load->error_flags, ERR_LOAD_SHEDDING)
            && load->port->bus->voltage
                   > dc_bus_src_control_voltage(load->port->bus, load->reconnect_voltage)
            && uptime() - load->lvd_timestamp > load->lvd_recovery_delay)
        {
            flags_clear(&load->error_flags, ERR_LOAD_SHEDDING);
        }

        if (flags_check(&load->error_flags, ERR_LOAD_OVERCURRENT | ERR_LOAD_VOLTAGE_DIP)
            && uptime() - load->oc_timestamp > load->oc_recovery_delay)
        {
            flags_clear(&load->error_flags, ERR_LOAD_OVERCURRENT | ERR_LOAD_VOLTAGE_DIP);
        }

        if (flags_check(&load->error_flags, ERR_LOAD_OVERVOLTAGE)
            && load->port->bus->voltage < (dc_bus_series_voltage(load->port->bus, load->overvoltage)
                                           - load->ov_hysteresis)
            && load->port->bus->voltage < (PCB_LS_VOLTAGE_MAX - load->ov_hysteresis))
        {
            flags_clear(&load->error_flags, ERR_LOAD_OVERVOLTAGE);
        }

        if (flags_check(&load->error_flags, ERR_LOAD_BUS_SRC_CURRENT)
            && load->port->bus->src_current_margin < 0)
        {
            flags_clear(&load->error_flags, ERR_LOAD_BUS_SRC_CURRENT);
        }

        if (flags_check(&load->error_flags, ERR_LOAD_SHORT_CIRCUIT) && load->enable == false) {
            // stay here until the charge controller is reset or load is manually switched off
            flags_clear(&load->error_flags, ERR_LOAD_SHORT_CIRCUIT);
        }

        // finally switch on if all errors were resolved and at least 1A src current is available
        if (load->enable == true && !load->error_flags
            && load->port->bus->src_current_margin < -1.0F)
        {
            switch_set(load, true);
            load->state = LOAD_STATE_ON;
        }
    }

    load->info = load->error_flags > 0 ? -load->error_flags : load->state;
}

void load_stop(struct load_output *load, uint32_t flag)
{
    switch_set(load, false);
    load->state = LOAD_STATE_OFF;
    flags_set(&load->error_flags, flag);

    // flicker the load LED if failure was most probably caused by the user
    if (flags_check(&load->error_flags,
                    ERR_LOAD_OVERCURRENT | ERR_LOAD_VOLTAGE_DIP | ERR_LOAD_SHORT_CIRCUIT))
    {
#if LED_EXISTS(load)
        leds_flicker(LED_POS(load), LED_TIMEOUT_INFINITE);
#endif
        load->oc_timestamp = uptime();
    }
}

void load_set_voltage_limits(struct load_output *load, float lvd, float lvr, float ov)
{
    load->disconnect_voltage = lvd;
    load->reconnect_voltage = lvr;

    load->overvoltage = ov;
}

static void switch_set(struct load_output *load, bool on)
{
    if (load->led >= 0) {
        leds_set(load->led, on, LED_TIMEOUT_INFINITE);
    }

    if (device_is_ready(load->power_switch)) {
        if (on) {
            power_switch_on(load->power_switch);
        }
        else {
            power_switch_off(load->power_switch);
        }
    }
}

static void short_circuit_callback(const struct device *dev, uint32_t events, void *user_data)
{
    load_stop(user_data, ERR_LOAD_SHORT_CIRCUIT);
}

#endif /* BOARD_HAS_LOAD_OUTPUT */
