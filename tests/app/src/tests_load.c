/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "daq.h"
#include "daq_stub.h"
#include "tests.h"

#include <math.h>
#include <stdio.h>
#include <time.h>

#include "setup.h"

#include <libresolar/drivers/power_switch.h>

static const struct device *const load_switch = DEVICE_DT_GET(LOAD_SWITCH_NODE);

static void setup_load(struct load_output *l, bool on, int num_batteries)
{
    l->overvoltage = 14.6;
    l->port->current = 0;
    l->port->pos_current_limit = 10;
    l->port->bus->series_multiplier = num_batteries;
    l->port->bus->voltage = 14 * num_batteries;
    l->port->bus->sink_voltage_intercept = 14.4;
    l->port->bus->src_voltage_intercept = 12;
    l->port->bus->sink_current_margin = 10;
    l->port->bus->src_current_margin = -10;
    l->junction_temperature = 25;
    l->error_flags = 0;
    l->enable = true;

    if (on) {
        power_switch_on(load_switch);
        l->state = LOAD_STATE_ON;

        // check if it stays on
        load_control(l);
        zassert_equal(l->state, LOAD_STATE_ON);
    }
}

ZTEST(load, test_control_off_to_on_if_everything_fine)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, false, 1);
    zassert_false(power_switch_is_on(load_switch));

    load_out.enable = true;
    load_control(&load_out);
    zassert_equal(load_out.error_flags, 0);
    zassert_equal(load_out.state, LOAD_STATE_ON);
    zassert_true(power_switch_is_on(load_switch));
}

ZTEST(load, test_control_off_to_on_if_everything_fine_dual_battery)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, false, 2);

    load_out.enable = true;
    load_control(&load_out);
    zassert_equal(load_out.error_flags, 0);
    zassert_equal(load_out.state, LOAD_STATE_ON);
}

ZTEST(load, test_control_on_to_off_shedding)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, true, 1);

    bus.voltage = load_out.disconnect_voltage - 0.1f;
    load_control(&load_out);
    zassert_equal(load_out.error_flags, ERR_LOAD_SHEDDING);
    zassert_equal(load_out.state, LOAD_STATE_OFF);
    zassert_false(power_switch_is_on(load_switch));
}

ZTEST(load, test_control_on_to_off_overvoltage)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, true, 1);

    bus.voltage = bus.sink_voltage_intercept + 0.6f;

    // increase debounce counter to 1 before limit
    for (int i = 0; i < CONFIG_CONTROL_FREQUENCY; i++) {
        load_control(&load_out);
    }

    zassert_equal(load_out.error_flags, 0);
    zassert_equal(load_out.state, LOAD_STATE_ON);

    load_control(&load_out); // once more
    zassert_equal(load_out.error_flags, ERR_LOAD_OVERVOLTAGE);
    zassert_equal(load_out.state, LOAD_STATE_OFF);
}

ZTEST(load, test_control_on_to_off_overvoltage_dual_battery)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, true, 2);

    bus.voltage = (bus.sink_voltage_intercept + 0.6f) * bus.series_multiplier;

    // increase debounce counter to 1 before limit
    for (int i = 0; i < CONFIG_CONTROL_FREQUENCY; i++) {
        load_control(&load_out);
    }

    zassert_equal(load_out.error_flags, 0);
    zassert_equal(load_out.state, LOAD_STATE_ON);

    load_control(&load_out); // once more
    zassert_equal(load_out.error_flags, ERR_LOAD_OVERVOLTAGE);
    zassert_equal(load_out.state, LOAD_STATE_OFF);
}

ZTEST(load, test_control_on_to_off_overcurrent)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, true, 1);

    // current slightly below factor 2 so that it is not switched off immediately
    load_out.port->current = DT_PROP(LOAD_SWITCH_NODE, current_max) * 1.9f;
    load_control(&load_out);
    zassert_equal(load_out.state, LOAD_STATE_ON);

    // almost 2x current = 4x heat generation: Should definitely trigger after waiting one time
    // constant
    int trigger_steps = DT_PROP(DT_PATH(pcb), mosfets_tau_ja) * CONFIG_CONTROL_FREQUENCY;
    for (int i = 0; i <= trigger_steps; i++) {
        load_control(&load_out);
    }
    zassert_equal(load_out.error_flags, ERR_LOAD_OVERCURRENT);
    zassert_equal(load_out.state, LOAD_STATE_OFF);
}

ZTEST(load, test_control_on_to_off_voltage_dip)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, true, 1);

    load_stop(&load_out, ERR_LOAD_VOLTAGE_DIP);
    load_control(&load_out);
    zassert_equal(load_out.error_flags, ERR_LOAD_VOLTAGE_DIP);
    zassert_equal(load_out.state, LOAD_STATE_OFF);
}

ZTEST(load, test_control_on_to_off_bus_limit)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, true, 1);

    load_out.port->bus->src_current_margin = 0;
    load_control(&load_out);
    zassert_equal(load_out.error_flags, ERR_LOAD_BUS_SRC_CURRENT);
    zassert_equal(load_out.state, LOAD_STATE_OFF);
}

ZTEST(load, test_control_on_to_off_if_enable_false)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, true, 1);

    load_out.enable = false;
    load_control(&load_out);
    zassert_equal(load_out.state, LOAD_STATE_OFF);
    zassert_equal(load_out.error_flags, 0);
}

ZTEST(load, test_control_off_shedding_to_on_after_delay)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, false, 1);
    load_out.error_flags = ERR_LOAD_SHEDDING;

    load_out.lvd_timestamp = time(NULL) - load_out.lvd_recovery_delay + 1;
    load_control(&load_out);
    zassert_equal(load_out.error_flags, ERR_LOAD_SHEDDING);
    zassert_equal(load_out.state, LOAD_STATE_OFF);

    load_out.lvd_timestamp = time(NULL) - load_out.lvd_recovery_delay - 1;
    load_control(&load_out);
    zassert_equal(load_out.error_flags, 0);
    zassert_equal(load_out.state, LOAD_STATE_ON);
}

ZTEST(load, test_control_off_overcurrent_to_on_after_delay)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, false, 1);
    load_out.error_flags = ERR_LOAD_OVERCURRENT;

    load_out.oc_timestamp = time(NULL) - load_out.oc_recovery_delay + 1;
    load_control(&load_out);
    zassert_equal(load_out.error_flags, ERR_LOAD_OVERCURRENT);
    zassert_equal(load_out.state, LOAD_STATE_OFF);

    load_out.oc_timestamp = time(NULL) - load_out.oc_recovery_delay - 1;
    load_control(&load_out);
    zassert_equal(load_out.error_flags, 0);
    zassert_equal(load_out.state, LOAD_STATE_ON);
}

ZTEST(load, test_control_off_overvoltage_to_on_at_lower_voltage)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, false, 1);
    bus.voltage = load_out.overvoltage + 0.1f;
    load_out.error_flags = ERR_LOAD_OVERVOLTAGE;

    load_control(&load_out);
    zassert_equal(load_out.error_flags, ERR_LOAD_OVERVOLTAGE);
    zassert_equal(load_out.state, LOAD_STATE_OFF);

    bus.voltage = load_out.overvoltage - 0.1f; // test hysteresis
    load_control(&load_out);
    zassert_equal(load_out.error_flags, ERR_LOAD_OVERVOLTAGE);
    zassert_equal(load_out.state, LOAD_STATE_OFF);

    bus.voltage = load_out.overvoltage - load_out.ov_hysteresis - 0.1f;
    load_control(&load_out);
    zassert_equal(load_out.error_flags, 0);
    zassert_equal(load_out.state, LOAD_STATE_ON);
}

ZTEST(load, test_control_off_overvoltage_to_on_at_lower_voltage_dual_battery)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, false, 2);
    bus.voltage = (load_out.overvoltage + 0.1f) * bus.series_multiplier;
    load_out.error_flags = ERR_LOAD_OVERVOLTAGE;

    load_control(&load_out);
    zassert_equal(load_out.error_flags, ERR_LOAD_OVERVOLTAGE);
    zassert_equal(load_out.state, LOAD_STATE_OFF);

    bus.voltage = (load_out.overvoltage - 0.1f) * bus.series_multiplier; // test hysteresis
    load_control(&load_out);
    zassert_equal(load_out.error_flags, ERR_LOAD_OVERVOLTAGE);
    zassert_equal(load_out.state, LOAD_STATE_OFF);

    bus.voltage = (load_out.overvoltage - load_out.ov_hysteresis - 0.1f) * bus.series_multiplier;
    load_control(&load_out);
    zassert_equal(load_out.error_flags, 0);
    zassert_equal(load_out.state, LOAD_STATE_ON);
}

ZTEST(load, test_control_off_short_circuit_flag_reset)
{
    struct dc_bus bus;
    struct power_port port;
    struct load_output load_out;
    dc_bus_init(&bus);
    power_port_init(&port, &bus, false);
    load_init(&load_out, &port, load_switch, -1);
    setup_load(&load_out, false, 1);
    load_out.error_flags = ERR_LOAD_SHORT_CIRCUIT;

    load_control(&load_out);
    zassert_equal(load_out.error_flags, ERR_LOAD_SHORT_CIRCUIT);
    zassert_equal(load_out.state, LOAD_STATE_OFF);

    load_out.enable = false; // this is like a manual reset
    load_control(&load_out);
    zassert_equal(load_out.error_flags, 0);
    zassert_equal(load_out.state, LOAD_STATE_OFF);

    load_out.enable = true;
    load_control(&load_out);
    zassert_equal(load_out.state, LOAD_STATE_ON);
}

ZTEST_SUITE(load, NULL, NULL, NULL, NULL, NULL);
