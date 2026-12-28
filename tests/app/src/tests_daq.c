/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include <libresolar/drivers/daq_emul.h>

#include "daq.h"
#include "daq_stub.h"
#include "helper.h"
#include "setup.h"
#include "tests.h"

#include <stdint.h>

static AdcValues adcval;

ZTEST(daq, test_check_solar_terminal_readings)
{
    assert_float_equal(roundf(hv_terminal.bus->voltage * 10) / 10, adcval.solar_voltage);
    assert_float_equal(-roundf(hv_terminal.current * 10) / 10,
                       adcval.dcdc_current / adcval.solar_voltage * adcval.battery_voltage);
}

ZTEST(daq, test_check_bat_terminal_readings)
{
    assert_float_equal(roundf(lv_terminal.bus->voltage * 10) / 10, adcval.battery_voltage);
    assert_float_equal(roundf(lv_terminal.current * 10) / 10,
                       adcval.dcdc_current - adcval.load_current);
}

ZTEST(daq, test_check_load_terminal_readings)
{
    assert_float_equal(roundf(load.port->bus->voltage * 10) / 10, adcval.battery_voltage);
    assert_float_equal(roundf(load.port->current * 10) / 10, adcval.load_current);
}

void check_temperature_readings()
{
    assert_float_equal(roundf(charger.bat_temperature * 10) / 10, adcval.bat_temperature);
}

ZTEST(daq, test_adc_alert_lv_undervoltage_triggering)
{
    device_status_clear_error(&dev_stat, ERR_ANY_ERROR);
    battery_conf_init(&bat_conf, BAT_TYPE_LFP, 4, 100);
    daq_set_lv_limits(bat_conf.absolute_max_voltage, bat_conf.absolute_min_voltage);
    prepare_adc_filtered();
    daq_emul_process(DAQ_DEV, DAQ_CH(v_low));

    // undervoltage test
    adcval.battery_voltage = bat_conf.absolute_min_voltage - 0.1f;
    prepare_adc_readings(adcval);
    daq_emul_process(DAQ_DEV, DAQ_CH(v_low));
    zassert_equal(device_status_has_error(&dev_stat, ERR_LOAD_VOLTAGE_DIP), false);
    daq_emul_process(DAQ_DEV, DAQ_CH(v_low));
    load_control(&load);
    zassert_equal(flags_check(&load.error_flags, ERR_LOAD_VOLTAGE_DIP), true);
    zassert_equal(load.state, LOAD_STATE_OFF);

    // reset values
    adcval.battery_voltage = 13;
    prepare_adc_readings(adcval);
    prepare_adc_filtered();
    daq_update();

    charger_discharge_control(&charger, &bat_conf);
    zassert_equal(device_status_has_error(&dev_stat, ERR_BAT_UNDERVOLTAGE), false); // ToDo
}

ZTEST(daq, test_adc_alert_lv_overvoltage_triggering)
{
    device_status_clear_error(&dev_stat, ERR_ANY_ERROR);
    battery_conf_init(&bat_conf, BAT_TYPE_LFP, 4, 100);
    daq_set_lv_limits(bat_conf.absolute_max_voltage, bat_conf.absolute_min_voltage);
    prepare_adc_filtered();
    daq_emul_process(DAQ_DEV, DAQ_CH(v_low));

    dcdc.state = DCDC_CONTROL_MPPT;

    // overvoltage test
    adcval.battery_voltage = bat_conf.absolute_max_voltage + 0.1f;
    prepare_adc_readings(adcval);
    daq_emul_process(DAQ_DEV, DAQ_CH(v_low));
    zassert_equal(device_status_has_error(&dev_stat, ERR_BAT_OVERVOLTAGE), false);
    daq_emul_process(DAQ_DEV, DAQ_CH(v_low));
    zassert_equal(device_status_has_error(&dev_stat, ERR_BAT_OVERVOLTAGE), true);
    // zassert_equal(pwm_switch_active(&pwm_switch), false);
    zassert_equal(dcdc.state, DCDC_CONTROL_OFF);

    // reset values
    adcval.battery_voltage = 12;
    prepare_adc_readings(adcval);
    prepare_adc_filtered();
    daq_update();

    charger.time_state_changed = time(NULL) - bat_conf.time_limit_recharge - 1;
    charger_charge_control(&charger, &bat_conf);
    zassert_equal(device_status_has_error(&dev_stat, ERR_BAT_OVERVOLTAGE), false);
}

ZTEST(daq, test_adc_alert_hv_overvoltage_triggering)
{
    device_status_clear_error(&dev_stat, ERR_ANY_ERROR);
    daq_set_hv_limit(DT_PROP(DT_PATH(pcb), hs_voltage_max));
    prepare_adc_filtered();
    daq_emul_process(DAQ_DEV, DAQ_CH(v_high));

    // overvoltage test
    adcval.solar_voltage = 85.0F;
    prepare_adc_readings(adcval);
    daq_emul_process(DAQ_DEV, DAQ_CH(v_high));
    zassert_equal(device_status_has_error(&dev_stat, ERR_DCDC_HS_OVERVOLTAGE), false);
    daq_emul_process(DAQ_DEV, DAQ_CH(v_high));
    zassert_equal(device_status_has_error(&dev_stat, ERR_DCDC_HS_OVERVOLTAGE), true);
    zassert_equal(dcdc.state, DCDC_CONTROL_OFF);
}

ZTEST(daq, test_adc_alert_lv_input_overvoltage_triggering)
{
    const float limit = 20.0F;

    device_status_clear_error(&dev_stat, ERR_ANY_ERROR);
    daq_set_lv_input_limit(limit);
    dcdc.state = DCDC_CONTROL_MPPT;
    charger.state = CHG_STATE_BULK;

    // fast voltage rise below the limit must not trigger the alert
    adcval.battery_voltage = limit - 0.5F;
    prepare_adc_readings(adcval);
    daq_emul_process(DAQ_DEV, DAQ_CH(v_low));
    daq_emul_process(DAQ_DEV, DAQ_CH(v_low));
    zassert_equal(device_status_has_error(&dev_stat, ERR_ANY_ERROR), false);
    zassert_equal(dcdc.state, DCDC_CONTROL_MPPT);

    // overvoltage test
    adcval.battery_voltage = limit + 0.5F;
    prepare_adc_readings(adcval);
    daq_emul_process(DAQ_DEV, DAQ_CH(v_low));
    zassert_equal(device_status_has_error(&dev_stat, ERR_DCDC_LS_OVERVOLTAGE), false);
    daq_emul_process(DAQ_DEV, DAQ_CH(v_low));
    zassert_equal(device_status_has_error(&dev_stat, ERR_DCDC_LS_OVERVOLTAGE), true);
    zassert_equal(device_status_has_error(&dev_stat, ERR_BAT_OVERVOLTAGE), false);
    zassert_equal(dcdc.state, DCDC_CONTROL_OFF);
    zassert_equal(charger.state, CHG_STATE_BULK);
}

/** Data acquisition tests
 *
 * Purpose: Check if raw data from 2 voltage and 2 current measurements are converted
 * to calculated voltage/current measurements of different DC buses
 */
static void daq_before(void *fixture)
{
    ARG_UNUSED(fixture);

    adcval.bat_temperature = 25;
    adcval.battery_voltage = 12;
    adcval.dcdc_current = 3;
    adcval.internal_temperature = 25;
    adcval.load_current = 1;
    adcval.solar_voltage = 30;
    prepare_adc_readings(adcval);
    prepare_adc_filtered();

    // call original daq_update function
    daq_update();
}

ZTEST_SUITE(daq, NULL, NULL, daq_before, NULL, NULL);
