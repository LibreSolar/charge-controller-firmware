/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <zephyr/kernel.h>

#include <stdio.h>

#include "bat_charger.h"
#include "board.h"
#include "dcdc.h"
#include "device_status.h"
#include "load.h"
#include "power_port.h"
#include "pwm_switch.h"
#include "thingset.h"

extern struct dc_bus lv_bus;
extern struct power_port lv_terminal;

#if BOARD_HAS_DCDC
extern struct dc_bus hv_bus;
extern struct power_port hv_terminal;
extern struct dcdc dcdc;
#endif

#if BOARD_HAS_PWM_PORT
extern struct power_port pwm_port;
extern struct pwm_switch pwm_switch;
#endif

/*
 * Aliases for the ports depending on the configured use case (macros instead of pointers, so that
 * they can be used in static initializers, e.g. for ThingSet data objects)
 */
#if CONFIG_HV_TERMINAL_SOLAR
#define solar_terminal hv_terminal
#elif CONFIG_LV_TERMINAL_SOLAR
#define solar_terminal lv_terminal
#elif CONFIG_PWM_TERMINAL_SOLAR
#define solar_terminal pwm_port
#endif

#if CONFIG_HV_TERMINAL_NANOGRID
#define grid_terminal hv_terminal
#endif

#if CONFIG_LV_TERMINAL_BATTERY
#define bat_terminal lv_terminal
#elif CONFIG_HV_TERMINAL_BATTERY
#define bat_terminal hv_terminal
#endif

extern struct device_status dev_stat;
extern struct charger charger;
extern struct bat_conf bat_conf;
extern struct bat_conf bat_conf_user;

#if BOARD_HAS_LOAD_OUTPUT
extern struct power_port load_port;
extern struct load_output load;
#endif

#if BOARD_HAS_USB_OUTPUT
extern struct power_port usb_port;
extern struct load_output usb_pwr;
#endif

extern uint32_t timestamp;

/**
 * Perform some device setup tasks (currently only used in Zephyr)
 */
void setup();
