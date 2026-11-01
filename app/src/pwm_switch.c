/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "pwm_switch.h"

#include <zephyr/kernel.h>

#include <stdio.h>
#include <string.h>
#include <time.h>

#include "board.h"
#include "daq.h"
#include "device_status.h"
#include "helper.h"

#include <libresolar/drivers/power_switch.h>

LOG_MODULE_REGISTER(pwm_switch, CONFIG_PWM_LOG_LEVEL);

#if BOARD_HAS_PWM_PORT

#define PWM_CURRENT_MAX (DT_PROP(PWM_SWITCH_NODE, current_max))

// duty cycle step corresponding to 100 us on-time
#define PWM_DUTY_STEP (DT_PROP(PWM_SWITCH_NODE, frequency) / 10000.0F)

static void pwm_edge_callback(const struct device *dev, uint32_t events, void *user_data);

bool pwm_switch_active(struct pwm_switch *sw)
{
    return power_switch_is_on(sw->power_switch);
}

bool pwm_switch_signal_high(struct pwm_switch *sw)
{
    return power_switch_is_conducting(sw->power_switch);
}

void pwm_switch_init(struct pwm_switch *sw, struct power_port *port, const struct device *dev)
{
    memset(sw, 0, sizeof(*sw));

    sw->port = port;
    sw->power_switch = dev;
    sw->enable = true;
    sw->offset_voltage_start = 2.0F;
    sw->restart_interval = 60;
    sw->off_timestamp = -10000;

    if (!device_is_ready(sw->power_switch)) {
        LOG_ERR("PWM switch not ready");
        sw->enable = false;
        return;
    }

    power_switch_set_callback(sw->power_switch, POWER_SWITCH_EVENT_PWM_EDGE, pwm_edge_callback, sw);
}

static void pwm_edge_callback(const struct device *dev, uint32_t events, void *user_data)
{
    // turning the PWM switch on creates a short voltage rise, so inhibit alerts by 10 ms
    // at each rising edge if switch is not continuously on
    daq_inhibit_alert(DAQ_DEV, DAQ_CH(v_low), DAQ_ALERT_UPPER, 10);
}

static void duty_cycle_step(struct pwm_switch *sw, int steps)
{
    // setting is ignored by the driver if the new duty cycle is out of range
    power_switch_set_duty_cycle(sw->power_switch,
                                pwm_switch_get_duty_cycle(sw) + steps * PWM_DUTY_STEP);
}

void pwm_switch_test(struct pwm_switch *sw)
{
    if (pwm_switch_active(sw) && sw->enable == false) {
        power_switch_off(sw->power_switch);
        sw->off_timestamp = uptime();
        LOG_INF("PWM test mode stop.");
    }
    else if (!pwm_switch_active(sw) && sw->enable == true) {
        // turning the PWM switch on creates a short voltage rise, so inhibit alerts by 50 ms
        daq_inhibit_alert(DAQ_DEV, DAQ_CH(v_low), DAQ_ALERT_UPPER, 50);
        power_switch_set_duty_cycle(sw->power_switch, 0.9F);
        power_switch_on(sw->power_switch);
        LOG_INF("PWM test mode start.");
    }
}

void pwm_switch_control(struct pwm_switch *sw)
{
    if (pwm_switch_active(sw)) {
        if (sw->port->current < -0.1F) {
            sw->power_good_timestamp = uptime(); // reset the time
        }

        if (sw->port->neg_current_limit == 0
            || (uptime() - sw->power_good_timestamp > 10) // low power since 10s
            || sw->port->current > 0.5F      // discharging battery into solar panel --> stop
            || sw->port->bus->voltage < 9.0F // not enough voltage for MOSFET drivers anymore
            || sw->enable == false)
        {
            power_switch_off(sw->power_switch);
            sw->off_timestamp = uptime();
            LOG_INF("PWM charger stop, current = %d mA", (int)(sw->port->current * 1000.0F));
        }
        else if (sw->port->bus->voltage > dc_bus_sink_control_voltage(sw->port->bus, 0) + 0.3F) {
            power_switch_off(sw->power_switch);
            sw->off_timestamp = uptime();
            device_status_set_error(&dev_stat, ERR_PWM_SWITCH_OVERVOLTAGE);
            LOG_INF("PWM charger stop, overvoltage.");
        }
        else if (sw->port->bus->voltage
                     > dc_bus_sink_control_voltage(sw->port->bus, 0) // bus voltage above target
                 || sw->port->current < sw->port->neg_current_limit  // port current limit exceeded
                 || sw->port->current < -PWM_CURRENT_MAX)            // PCB current limit exceeded
        {
            // decrease power, as limits were reached

            // the gate driver switch-off time is quite high (fall time around 1ms), so very short
            // on or off periods (duty cycle close to 0 and 1) should be avoided
            if (pwm_switch_get_duty_cycle(sw) > 0.95F) {
                // prevent very short off periods
                power_switch_set_duty_cycle(sw->power_switch, 0.95F);
            }
            else if (pwm_switch_get_duty_cycle(sw) < 0.05F) {
                // prevent very short on periods and switch completely off instead
                power_switch_off(sw->power_switch);
                sw->off_timestamp = uptime();
                // consider this as overvoltage in order to start again with 5% duty cycle
                device_status_set_error(&dev_stat, ERR_PWM_SWITCH_OVERVOLTAGE);
                LOG_INF("PWM charger stop, no further derating possible.");
            }
            else {
                // decrease the power with large steps to prevent long-term overvoltages if
                // the PWM switch was started with full battery and high solar irradiation
                duty_cycle_step(sw, -10);
            }
        }
        else {
            // increase power (if not yet at 100% duty cycle)

            if (pwm_switch_get_duty_cycle(sw) > 0.95F) {
                // prevent very short off periods and switch completely on instead
                power_switch_set_duty_cycle(sw->power_switch, 1);
            }
            else {
                duty_cycle_step(sw, 1);
            }
        }

        if (device_status_has_error(&dev_stat, ERR_PWM_SWITCH_OVERVOLTAGE)
            && sw->port->bus->voltage < dc_bus_sink_control_voltage(sw->port->bus, 0) - 0.5F)
        {
            device_status_clear_error(&dev_stat, ERR_PWM_SWITCH_OVERVOLTAGE);
        }
    }
    else {
        if (sw->port->bus->sink_current_margin > 0 && // charging allowed
            sw->port->bus->voltage < dc_bus_sink_control_voltage(sw->port->bus, 0)
            && sw->ext_voltage > sw->port->bus->voltage + sw->offset_voltage_start
            && uptime() > (sw->off_timestamp + sw->restart_interval) && sw->enable == true)
        {
            // turning the PWM switch on creates a short voltage rise, so inhibit alerts by 50 ms
            daq_inhibit_alert(DAQ_DEV, DAQ_CH(v_low), DAQ_ALERT_UPPER, 50);

            if (device_status_has_error(&dev_stat, ERR_PWM_SWITCH_OVERVOLTAGE)) {
                // start with minimum duty cycle in order to prevent another overvoltage event
                power_switch_set_duty_cycle(sw->power_switch, 0.05F);
                power_switch_on(sw->power_switch);
            }
            else {
                power_switch_set_duty_cycle(sw->power_switch, 1.0F);
                power_switch_on(sw->power_switch);
            }

            sw->power_good_timestamp = uptime();
            LOG_INF("PWM charger start.");
        }
    }
}

void pwm_switch_stop(struct pwm_switch *sw)
{
    power_switch_off(sw->power_switch);
    sw->off_timestamp = uptime();
}

float pwm_switch_get_duty_cycle(struct pwm_switch *sw)
{
    return power_switch_get_duty_cycle(sw->power_switch);
}

#endif /* BOARD_HAS_PWM_PORT */
