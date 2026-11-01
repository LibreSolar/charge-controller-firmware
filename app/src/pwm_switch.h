/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef PWM_SWITCH_H
#define PWM_SWITCH_H

/**
 * @file
 *
 * @brief PWM charger MOSFET switch control functions
 *
 * Only used for PWM solar charge controllers.
 */

#include <stdbool.h>
#include <time.h>

#include "power_port.h"

#include <zephyr/device.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * PWM charger type
 *
 * Contains all data belonging to the PWM switching sub-component.
 */
struct pwm_switch
{
    /**
     * Power port of the switch (contains current measurement and DC bus)
     */
    struct power_port *port;

    /**
     * Power switch device
     */
    const struct device *power_switch;

    /**
     * Voltage measurement at terminal (external, usually solar panel voltage)
     */
    float ext_voltage;

    /**
     * Enable switch, true by default. Can be used to completely disable the PWM power stage.
     */
    bool enable;

    /**
     * Offset voltage of solar panel vs. battery to start charging (V)
     */
    float offset_voltage_start;

    /**
     * Interval to wait before retrying charging after low solar power cut-off or overvoltage
     * event (s)
     */
    uint32_t restart_interval;

    /**
     * Time when charger was switched off last time
     *
     * Initialized with large negative value to start immediately after reset.
     */
    time_t off_timestamp;

    /**
     * Last time the current through the switch was above minimum
     */
    time_t power_good_timestamp;
};

/**
 * Initialize PWM switch struct
 *
 * @param sw PWM switch
 * @param port Power port of the switch
 * @param power_switch Power switch device generating the PWM signal
 */
void pwm_switch_init(struct pwm_switch *sw, struct power_port *port,
                     const struct device *power_switch);

/**
 * Main control function for the PWM switching algorithm
 *
 * @param sw PWM switch
 */
void pwm_switch_control(struct pwm_switch *sw);

/**
 * Test mode for PWM switch
 *
 * Sets duty cycle to 90% and listens to enable/disable signal
 *
 * @param sw PWM switch
 */
void pwm_switch_test(struct pwm_switch *sw);

/**
 * Fast stop function (bypassing control loop)
 *
 * May be called from an ISR which detected overvoltage / overcurrent conditions.
 *
 * PWM port will be restarted automatically from control function if condtions are valid.
 *
 * @param sw PWM switch
 */
void pwm_switch_stop(struct pwm_switch *sw);

/**
 * Read the general on/off status of PWM switching
 *
 * @param sw PWM switch
 *
 * @returns true if on
 */
bool pwm_switch_active(struct pwm_switch *sw);

/**
 * Read the current high or low state of the PWM signal
 *
 * @param sw PWM switch
 *
 * @returns true if high, false if low
 */
bool pwm_switch_signal_high(struct pwm_switch *sw);

/**
 * Read the currently set duty cycle
 *
 * @param sw PWM switch
 *
 * @returns Duty cycle between 0.0 and 1.0
 */
float pwm_switch_get_duty_cycle(struct pwm_switch *sw);

#ifdef __cplusplus
}
#endif

#endif /* PWM_SWITCH_H */
