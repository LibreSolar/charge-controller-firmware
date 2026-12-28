/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef UNIT_TEST

#include <stdio.h>
#include <zephyr/device.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/task_wdt/task_wdt.h>

#include "helper.h"
#include "setup.h"

#include <libresolar/drivers/half_bridge.h>

#include "bat_charger.h"   // battery settings and charger state machine
#include "daq.h"           // ADC using DMA and conversion to measurement values
#include "data_objects.h"  // for access to internal data via ThingSet
#include "dcdc.h"          // DC/DC converter control (hardware independent)
#include "device_status.h" // log data (error memory, min/max measurements, etc.)
#include "hardware.h" // hardware-related functions like load switch, LED control, watchdog, etc.
#include "leds.h"     // LED switching using charlieplexing
#include "load.h"     // load and USB output management
#if BOARD_HAS_PWM_PORT
#include "pwm_switch.h" // PWM charge controller
#endif

int main(void)
{
    printf("Hardware: Libre Solar %s (%s)\n", DT_PROP(DT_PATH(pcb), type),
           DT_PROP(DT_PATH(pcb), version_str));
    printf("Firmware: %s\n", FIRMWARE_VERSION_ID);

    task_wdt_init(DEVICE_DT_GET_OR_NULL(DT_NODELABEL(iwdg)));

    setup();

    battery_conf_init(&bat_conf, CONFIG_BAT_TYPE, CONFIG_BAT_NUM_CELLS, CONFIG_BAT_CAPACITY_AH);
    battery_conf_overwrite(&bat_conf, &bat_conf_user,
                           NULL); // initialize conf_user with same values

#if CONFIG_HV_TERMINAL_SOLAR || CONFIG_LV_TERMINAL_SOLAR || CONFIG_PWM_TERMINAL_SOLAR
    power_port_init_solar(&solar_terminal);
#endif

#if CONFIG_HV_TERMINAL_NANOGRID
    power_port_init_nanogrid(&grid_terminal);
#endif

    // make sure loaded configuration is valid
    data_objects_init();

    // Data Acquisition (DAQ) setup
    daq_setup();

#if BOARD_HAS_DCDC
    // requires the reference voltage, which may be calculated from initial measurements
    daq_set_hv_limit(DT_PROP(DT_PATH(pcb), hs_voltage_max));
#if CONFIG_LV_TERMINAL_SOLAR
    daq_set_lv_input_limit(DT_PROP(DT_PATH(pcb), ls_voltage_max));
#endif
#endif

    charger_detect_num_batteries(&charger, &bat_conf); // check if we have 24V instead of 12V system
    charger_init_terminal(&charger, &bat_conf);

#if BOARD_HAS_LOAD_OUTPUT
    load_set_voltage_limits(&load, bat_conf.load_disconnect_voltage,
                            bat_conf.load_reconnect_voltage, bat_conf.absolute_max_voltage);
#endif

#if BOARD_HAS_USB_OUTPUT
    load_set_voltage_limits(&usb_pwr,
                            bat_conf.load_disconnect_voltage - 0.1f, // keep on longer than load
                            bat_conf.load_reconnect_voltage, bat_conf.absolute_max_voltage);
#endif

    // wait until all threads are spawned before activating the watchdog
    k_sleep(K_MSEC(2500));

    int64_t t_start = k_uptime_get();

    while (true) {
        // loop runs exactly once per second and includes slow control tasks and energy calculation

        charger_discharge_control(&charger, &bat_conf);
        charger_charge_control(&charger, &bat_conf);

// energy + soc calculation must be called exactly once per second
#if BOARD_HAS_DCDC
        if (dcdc.state != DCDC_CONTROL_OFF) {
            power_port_energy_balance(&hv_terminal);
        }
#endif

#if BOARD_HAS_PWM_PORT
        if (pwm_switch_active(&pwm_switch) == 1) {
            power_port_energy_balance(pwm_switch.port);
        }
#endif

        power_port_energy_balance(&lv_terminal);

#if BOARD_HAS_LOAD_OUTPUT
        if (load.state == 1) {
            power_port_energy_balance(load.port);
        }
#endif

        device_status_update_energy(&dev_stat);
        device_status_update_min_max_values(&dev_stat);
        charger_update_soc(&charger, &bat_conf);

#if CONFIG_HS_MOSFET_FAIL_SAFE_PROTECTION && BOARD_HAS_DCDC
        if (device_status_has_error(&dev_stat, ERR_DCDC_HS_MOSFET_SHORT)) {
            dcdc_fuse_destruction(&dcdc);
        }
#endif

        leds_update_1s();

#if BOARD_HAS_LOAD_OUTPUT
        leds_update_soc(charger.soc, flags_check(&load.error_flags, ERR_LOAD_SHEDDING));
#else
        leds_update_soc(charger.soc, false);
#endif

        t_start += 1000;
        k_sleep(K_TIMEOUT_ABS_MS(t_start));
    }
}

void control_thread()
{
    int wdt_channel = task_wdt_add(200, task_wdt_callback, (void *)k_current_get());

    while (true) {
        // control loop runs at approx. 10 Hz

        bool charging = false;

        task_wdt_feed(wdt_channel);

        // convert ADC readings to meaningful measurement values
        daq_update();

#if !CONFIG_LV_TERMINAL_SOLAR
        // alerts should trigger only for transients, so update based on actual voltage
        daq_set_lv_limits(lv_terminal.bus->voltage * 1.2F, lv_terminal.bus->voltage * 0.8F);
#endif

        power_port_update_bus_current_margins(&lv_terminal);

#if BOARD_HAS_PWM_PORT
        pwm_switch_control(&pwm_switch);
        charging |= pwm_switch_active(&pwm_switch);
#endif

#if BOARD_HAS_DCDC
        power_port_update_bus_current_margins(&hv_terminal);
        dcdc_control(&dcdc); // control of DC/DC including MPPT algorithm
        charging |= half_bridge_is_enabled(dcdc.half_bridge);
#endif

        leds_set_charging(charging);

#if BOARD_HAS_LOAD_OUTPUT
        load_control(&load);
#endif

#if BOARD_HAS_USB_OUTPUT
        load_control(&usb_pwr);
#endif

        k_sleep(K_MSEC(100));
    }
}

// 2s delay for control thread as a safety feature: be able to re-flash before starting
// priority is set to -1 (=cooperative) to have higher priority than other threads incl. main
K_THREAD_DEFINE(control_thread_id, 1024, control_thread, NULL, NULL, NULL, -1, 0, 2000);

#endif // UNIT_TEST
