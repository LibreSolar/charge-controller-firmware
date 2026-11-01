/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#include "bat_charger.h"

#include <zephyr/kernel.h>

#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(bat_charger, CONFIG_BAT_LOG_LEVEL);

#include <math.h> // for fabs function
#include <stdio.h>
#include <string.h>

#include "board.h"
#include "device_status.h"
#include "helper.h"
#include "load.h"

extern struct device_status dev_stat;
extern struct load_output load;

// DISCHARGE_CURRENT_MAX used to estimate current-compensation of load disconnect voltage
#if BOARD_HAS_LOAD_OUTPUT
#define DISCHARGE_CURRENT_MAX DT_PROP(LOAD_SWITCH_NODE, current_max)
#else
#define DISCHARGE_CURRENT_MAX DT_PROP(DT_PATH(pcb), dcdc_current_max)
#endif

void battery_conf_init(struct bat_conf *bat, int type, int num_cells, float nominal_capacity)
{
    bat->nominal_capacity = nominal_capacity;

    // 1C should be safe for all batteries
    bat->charge_current_max = bat->nominal_capacity;
    bat->discharge_current_max = bat->nominal_capacity;

    bat->time_limit_recharge = 60;    // sec
    bat->topping_duration = 120 * 60; // sec

    bat->charge_temp_max = 50;
    bat->charge_temp_min = -10;
    bat->discharge_temp_max = 50;
    bat->discharge_temp_min = -10;

    switch (type) {
        case BAT_TYPE_FLOODED:
        case BAT_TYPE_AGM:
        case BAT_TYPE_GEL:
            bat->absolute_max_voltage = (float)(num_cells) * 2.45F;
            bat->topping_voltage = (float)(num_cells) * 2.4F;
            bat->recharge_voltage = (float)(num_cells) * 2.2F;

            // Cell-level thresholds based on EN 62509:2011 (both thresholds current-compensated)
            bat->load_disconnect_voltage = (float)(num_cells) * 1.95F;
            bat->load_reconnect_voltage = (float)(num_cells) * 2.10F;

            // assumption: Battery selection matching charge controller
            bat->internal_resistance = (float)(num_cells) * (1.95F - 1.80F) / DISCHARGE_CURRENT_MAX;

            bat->absolute_min_voltage = (float)(num_cells) * 1.6F;

            // Voltages during idle (no charging/discharging current)
            bat->ocv_full = (float)(num_cells) * ((type == BAT_TYPE_FLOODED) ? 2.10F : 2.15F);
            bat->ocv_empty = (float)(num_cells) * 1.90F;

            // https://batteryuniversity.com/learn/article/charging_the_lead_acid_battery
            bat->topping_cutoff_current = bat->nominal_capacity * 0.04F; // 3-5 % of C/1

            bat->float_enabled = true;
            bat->float_recharge_time = 30 * 60;
            // Values as suggested in EN 62509:2011
            bat->float_voltage = (float)(num_cells) * ((type == BAT_TYPE_FLOODED) ? 2.35F : 2.3F);

            // Enable for flooded batteries only, according to
            // https://discoverbattery.com/battery-101/equalizing-flooded-batteries-only
            bat->equalization_enabled = false;
            // Values as suggested in EN 62509:2011
            bat->equalization_voltage =
                (float)(num_cells) * ((type == BAT_TYPE_FLOODED) ? 2.50F : 2.45F);
            bat->equalization_duration = 60 * 60;
            bat->equalization_current_limit = (1.0F / 7.0F) * bat->nominal_capacity;
            bat->equalization_trigger_days = 60;
            bat->equalization_trigger_deep_cycles = 10;

            bat->temperature_compensation = -0.003F; // -3 mV/°C/cell
            break;

        case BAT_TYPE_LFP:
            bat->absolute_max_voltage = (float)(num_cells) * 3.60F;
            bat->topping_voltage = (float)(num_cells) * 3.55F; // CV voltage
            bat->recharge_voltage = (float)(num_cells) * 3.35F;

            bat->load_disconnect_voltage = (float)(num_cells) * 3.00F;
            bat->load_reconnect_voltage = (float)(num_cells) * 3.15F;

            // 5% voltage drop at max current
            bat->internal_resistance = bat->load_disconnect_voltage * 0.05F / DISCHARGE_CURRENT_MAX;
            bat->absolute_min_voltage = (float)(num_cells) * 2.0F;

            // will give really nonlinear SOC calculation because of flat OCV of LFP cells...
            bat->ocv_full = (float)(num_cells) * 3.4F;
            bat->ocv_empty = (float)(num_cells) * 3.0F;

            // C/10 cut-off at end of CV phase by default
            bat->topping_cutoff_current = bat->nominal_capacity / 10;

            bat->float_enabled = false;
            bat->equalization_enabled = false;
            bat->temperature_compensation = 0;
            bat->charge_temp_min = 0;
            break;

        case BAT_TYPE_NMC:
        case BAT_TYPE_NMC_HV:
            bat->topping_voltage = (float)(num_cells) * ((type == BAT_TYPE_NMC_HV) ? 4.35F : 4.20F);
            bat->absolute_max_voltage = bat->topping_voltage + (float)(num_cells) * 0.05F;
            bat->recharge_voltage = (float)(num_cells) * 3.9F;

            bat->load_disconnect_voltage = (float)(num_cells) * 3.3F;
            bat->load_reconnect_voltage = (float)(num_cells) * 3.6F;

            // 5% voltage drop at max current
            bat->internal_resistance = bat->load_disconnect_voltage * 0.05F / DISCHARGE_CURRENT_MAX;

            bat->absolute_min_voltage = (float)(num_cells) * 2.5F;

            bat->ocv_full = (float)(num_cells) * 4.0F;
            bat->ocv_empty = (float)(num_cells) * 3.0F;

            // C/10 cut-off at end of CV phase by default
            bat->topping_cutoff_current = bat->nominal_capacity / 10;

            bat->float_enabled = false;
            bat->equalization_enabled = false;
            bat->temperature_compensation = 0;
            bat->charge_temp_min = 0;
            break;

        case BAT_TYPE_CUSTOM:
#ifdef CONFIG_BAT_TYPE_CUSTOM
            bat->absolute_max_voltage =
                0.001F * (float)(CONFIG_BAT_NUM_CELLS * CONFIG_CELL_ABS_MAX_VOLTAGE_MV);

            bat->topping_voltage =
                0.001F * (float)(CONFIG_BAT_NUM_CELLS * CONFIG_CELL_TOPPING_VOLTAGE_MV);

            bat->recharge_voltage =
                0.001F * (float)(CONFIG_BAT_NUM_CELLS * CONFIG_CELL_RECHARGE_VOLTAGE_MV);

            bat->load_disconnect_voltage =
                0.001F * (float)(CONFIG_BAT_NUM_CELLS * CONFIG_CELL_DISCONNECT_VOLTAGE_MV);
            bat->load_reconnect_voltage =
                0.001F * (float)(CONFIG_BAT_NUM_CELLS * CONFIG_CELL_RECONNECT_VOLTAGE_MV);

            bat->internal_resistance =
                0.001F * (float)(CONFIG_BAT_NUM_CELLS * CONFIG_CELL_INTERNAL_RESISTANCE_MOHM);

            bat->absolute_min_voltage =
                0.001F * (float)(CONFIG_BAT_NUM_CELLS * CONFIG_CELL_ABS_MIN_VOLTAGE_MV);

            // Voltages during idle (no charging/discharging current)
            bat->ocv_full = 0.001F * (float)(CONFIG_BAT_NUM_CELLS * CONFIG_CELL_OCV_FULL_MV);
            bat->ocv_empty = 0.001F * (float)(CONFIG_BAT_NUM_CELLS * CONFIG_CELL_OCV_EMPTY_MV);

            // https://batteryuniversity.com/learn/article/charging_the_lead_acid_battery
            bat->topping_cutoff_current = bat->nominal_capacity * 0.04F; // 3-5 % of C/1

            bat->float_enabled = IS_ENABLED(CONFIG_CELL_FLOAT);
            bat->float_recharge_time = CONFIG_CELL_FLOAT_RECHARGE_TIME;
            bat->float_voltage =
                0.001F * (float)(CONFIG_BAT_NUM_CELLS * CONFIG_CELL_FLOAT_VOLTAGE_MV);

            bat->equalization_enabled = IS_ENABLED(CONFIG_CELL_EQUALIZATION);
            bat->equalization_voltage =
                0.001F * (float)(CONFIG_BAT_NUM_CELLS * CONFIG_CELL_EQUALIZATION_VOLTAGE_MV);
            bat->equalization_duration = CONFIG_CELL_EQUALIZATION_DURATION;
            bat->equalization_current_limit = (1.0F / 7.0F) * bat->nominal_capacity;
            bat->equalization_trigger_days = CONFIG_CELL_EQUALIZATION_TRIGGER_DAYS;
            bat->equalization_trigger_deep_cycles = CONFIG_CELL_EQUALIZATION_TRIGGER_DEEP_CYCLES;

            bat->temperature_compensation =
                0.001F * (float)(CONFIG_BAT_NUM_CELLS * CONFIG_CELL_TEMP_COMPENSATION_MV_K);

            bat->charge_temp_max = CONFIG_BAT_CHARGE_TEMP_MAX;
            bat->charge_temp_min = CONFIG_BAT_CHARGE_TEMP_MIN;
            bat->discharge_temp_max = CONFIG_BAT_DISCHARGE_TEMP_MAX;
            bat->discharge_temp_min = CONFIG_BAT_DISCHARGE_TEMP_MIN;
#else
            LOG_ERR("Custom battery type cannot be initialized at runtime.");
#endif
            break;
    }
}

// checks settings in bat_conf for plausibility
bool battery_conf_check(struct bat_conf *bat_conf)
{
    // things to check:
    // - load_disconnect/reconnect hysteresis makes sense?
    // - cutoff current not extremely low/high
    // - capacity plausible
    //

    const struct
    {
        bool ok;
        const char *text;
    } conditions[] = {
        { .ok = bat_conf->load_reconnect_voltage > (bat_conf->load_disconnect_voltage + 0.4f),
          .text = "Load Reconnect Voltage must be higher than Load Disconnect Voltage + 0.4" },
        { .ok = bat_conf->recharge_voltage < (bat_conf->topping_voltage - 0.4f),
          .text = "Recharge Voltage must be lower than Topping Voltage - 0.4" },
        { .ok = bat_conf->recharge_voltage > (bat_conf->load_disconnect_voltage + 1),
          .text = "Recharge Voltage must be higher than Load Disconnect Voltage + 1.0" },
        { .ok = bat_conf->load_disconnect_voltage > (bat_conf->absolute_min_voltage + 0.4f),
          .text = "Load Disconnecct Voltage must be higher than Absolute Min Voltage + 0.4" },
        { .ok = bat_conf->internal_resistance
                < bat_conf->load_disconnect_voltage * 0.1f / DISCHARGE_CURRENT_MAX,
          .text = "Internal Battery Resistance must not cause more than 10% drop at Max Discharge "
                  "Current" },
        { .ok =
              bat_conf->wire_resistance < bat_conf->topping_voltage * 0.03f / DISCHARGE_CURRENT_MAX,
          .text = "Wire Resistances must not cause more than 3% drop at Max Discharge Current" },
        { .ok = bat_conf->topping_cutoff_current < (bat_conf->nominal_capacity / 10.0f),
          .text = "Topping Cutoff Current must be less than 10% of Nominal Capacity (C/10)" },
        { .ok = bat_conf->topping_cutoff_current > 0.01f,
          .text = "Topping Cutoff Current must be higher than 0.01A" },
        { .ok = bat_conf->float_enabled == false
                || bat_conf->float_voltage < bat_conf->topping_voltage,
          .text = "Floating Charge Voltage must be lower than Topping Voltage" },
        { .ok = bat_conf->float_enabled == false
                || bat_conf->float_voltage > bat_conf->load_disconnect_voltage,
          .text = "Floating Charge Voltage must be higher than Topping Voltage" },
    };

    bool result = true;
    for (size_t i = 0; i < ARRAY_SIZE(conditions); i++) {
        if (!conditions[i].ok) {
            LOG_ERR("battery_conf_check: failed condition '%s'", conditions[i].text);
        }
        result = result && conditions[i].ok;
    }

    return result;
}

void battery_conf_overwrite(struct bat_conf *source, struct bat_conf *destination,
                            struct charger *charger)
{
    // TODO: stop DC/DC

    destination->topping_voltage = source->topping_voltage;
    destination->recharge_voltage = source->recharge_voltage;
    destination->load_reconnect_voltage = source->load_reconnect_voltage;
    destination->load_disconnect_voltage = source->load_disconnect_voltage;
    destination->absolute_max_voltage = source->absolute_max_voltage;
    destination->absolute_min_voltage = source->absolute_min_voltage;
    destination->charge_current_max = source->charge_current_max;
    destination->topping_cutoff_current = source->topping_cutoff_current;
    destination->topping_duration = source->topping_duration;
    destination->float_enabled = source->float_enabled;
    destination->float_voltage = source->float_voltage;
    destination->float_recharge_time = source->float_recharge_time;
    destination->charge_temp_max = source->charge_temp_max;
    destination->charge_temp_min = source->charge_temp_min;
    destination->discharge_temp_max = source->discharge_temp_max;
    destination->discharge_temp_min = source->discharge_temp_min;
    destination->temperature_compensation = source->temperature_compensation;
    destination->internal_resistance = source->internal_resistance;
    destination->wire_resistance = source->wire_resistance;

    // reset Ah counter and SOH if battery nominal capacity was changed
    if (destination->nominal_capacity != source->nominal_capacity) {
        destination->nominal_capacity = source->nominal_capacity;
        if (charger != NULL) {
            charger->discharged_Ah = 0;
            charger->usable_capacity = 0;
            charger->soh = 0;
        }
    }

    // TODO:
    // - update also DC/DC etc. (now this function only works at system startup)
    // - restart DC/DC
}

bool battery_conf_changed(struct bat_conf *a, struct bat_conf *b)
{
    return (a->topping_voltage != b->topping_voltage || a->recharge_voltage != b->recharge_voltage
            || a->load_reconnect_voltage != b->load_reconnect_voltage
            || a->load_disconnect_voltage != b->load_disconnect_voltage
            || a->absolute_max_voltage != b->absolute_max_voltage
            || a->absolute_min_voltage != b->absolute_min_voltage
            || a->charge_current_max != b->charge_current_max
            || a->topping_cutoff_current != b->topping_cutoff_current
            || a->topping_duration != b->topping_duration || a->float_enabled != b->float_enabled
            || a->float_voltage != b->float_voltage
            || a->float_recharge_time != b->float_recharge_time
            || a->charge_temp_max != b->charge_temp_max || a->charge_temp_min != b->charge_temp_min
            || a->discharge_temp_max != b->discharge_temp_max
            || a->discharge_temp_min != b->discharge_temp_min
            || a->temperature_compensation != b->temperature_compensation
            || a->internal_resistance != b->internal_resistance
            || a->wire_resistance != b->wire_resistance);
}

void charger_init(struct charger *charger, struct power_port *port)
{
    memset(charger, 0, sizeof(*charger));

    charger->port = port;
    charger->state = CHG_STATE_IDLE;
    charger->bat_temperature = 25;
    charger->soc = 100;
    charger->soh = 100;
    charger->time_state_changed = CHARGER_TIME_NEVER;
    charger->time_target_voltage_reached = CHARGER_TIME_NEVER;
    charger->time_last_equalization = CHARGER_TIME_NEVER;
    charger->time_last_ctrl_msg = CHARGER_TIME_NEVER;
}

void charger_detect_num_batteries(struct charger *charger, struct bat_conf *bat)
{
    if (charger->port->bus->voltage > bat->absolute_min_voltage * 2
        && charger->port->bus->voltage < bat->absolute_max_voltage * 2)
    {
        charger->port->bus->series_multiplier = 2;
        printf("Detected two batteries (total %.2f V max)\n", (double)bat->topping_voltage * 2);
    }
    else {
        printf("Detected single battery (%.2f V max)\n", (double)bat->topping_voltage);
    }
}

void charger_update_soc(struct charger *charger, struct bat_conf *bat_conf)
{
    static int soc_filtered = 0; // SOC / 100 for better filtering

    if (fabsf(charger->port->current) < 0.2f) {
        int soc_new = (int)((charger->port->bus->voltage - bat_conf->ocv_empty)
                            / (bat_conf->ocv_full - bat_conf->ocv_empty) * 10000.0f);

        if (soc_new > 500 && soc_filtered == 0) {
            // bypass filter during initialization
            soc_filtered = soc_new;
        }
        else {
            // filtering to adjust SOC very slowly
            soc_filtered += (soc_new - soc_filtered) / 100;
        }

        if (soc_filtered > 10000) {
            soc_filtered = 10000;
        }
        else if (soc_filtered < 0) {
            soc_filtered = 0;
        }
        charger->soc = soc_filtered / 100;
    }

    charger->discharged_Ah +=
        -charger->port->current / 3600.0F; // charged current is positive: change sign
}

static void enter_state(struct charger *charger, int next_state)
{
    LOG_DBG("Enter State: %d", next_state);
    charger->time_state_changed = uptime();
    charger->state = next_state;
}

void charger_discharge_control(struct charger *charger, struct bat_conf *bat_conf)
{
#if BOARD_HAS_LOAD_OUTPUT || BOARD_HAS_USB_OUTPUT

    if (!charger->empty) {
        // as we don't have a proper SOC estimation, we determine an empty battery by the main
        // load output being switched off
        if (flags_check(&load.error_flags, ERR_LOAD_SHEDDING)) {
            charger->empty = true;
            charger->num_deep_discharges++;

            if (charger->usable_capacity == 0.0F) {
                // reset to measured value if discharged the first time
                charger->usable_capacity = charger->discharged_Ah;
            }
            else {
                // slowly adapt new measurements with low-pass filter
                charger->usable_capacity =
                    0.8F * charger->usable_capacity + 0.2F * charger->discharged_Ah;
            }

            // simple SOH estimation
            charger->soh = charger->usable_capacity / bat_conf->nominal_capacity;
        }
    }
    else {
        if (!flags_check(&load.error_flags, ERR_LOAD_SHEDDING)) {
            charger->empty = false;
        }
    }

    // negative current limit = allowed battery discharge current
    if (charger->port->neg_current_limit < 0) {

        // This limit should normally never be reached, as the load output settings should be
        // higher. The flag can be used to trigger actions of last resort, e.g. deep-sleep
        // of the charge controller itself.
        if (charger->port->bus->voltage
            < dc_bus_src_control_voltage(charger->port->bus, bat_conf->absolute_min_voltage))
        {
            charger->port->neg_current_limit = 0;
            device_status_set_error(&dev_stat, ERR_BAT_UNDERVOLTAGE);
        }

        if (charger->bat_temperature > bat_conf->discharge_temp_max) {
            charger->port->neg_current_limit = 0;
            device_status_set_error(&dev_stat, ERR_BAT_DIS_OVERTEMP);
        }
        else if (charger->bat_temperature < bat_conf->discharge_temp_min) {
            charger->port->neg_current_limit = 0;
            device_status_set_error(&dev_stat, ERR_BAT_DIS_UNDERTEMP);
        }
    }
    else {
        // discharging currently not allowed. should we allow it?

        if (charger->port->bus->voltage >= dc_bus_src_control_voltage(
                charger->port->bus, bat_conf->absolute_min_voltage + 0.1F))
        {
            device_status_clear_error(&dev_stat, ERR_BAT_UNDERVOLTAGE);
        }

        if (charger->bat_temperature < bat_conf->discharge_temp_max - 1
            && charger->bat_temperature > bat_conf->discharge_temp_min + 1)
        {
            device_status_clear_error(&dev_stat, ERR_BAT_DIS_OVERTEMP | ERR_BAT_DIS_UNDERTEMP);
        }

        if (!device_status_has_error(&dev_stat, ERR_BAT_UNDERVOLTAGE | ERR_BAT_DIS_OVERTEMP
                                                    | ERR_BAT_DIS_UNDERTEMP))
        {
            // discharge current is stored as absolute value in bat_conf, but defined
            // as negative current for power port
            charger->port->neg_current_limit = -bat_conf->discharge_current_max;
        }
    }
#endif
}

void charger_charge_control(struct charger *charger, struct bat_conf *bat_conf)
{
    // check battery temperature for charging direction
    if (charger->bat_temperature > bat_conf->charge_temp_max) {
        charger->port->pos_current_limit = 0;
        device_status_set_error(&dev_stat, ERR_BAT_CHG_OVERTEMP);
        enter_state(charger, CHG_STATE_IDLE);
    }
    else if (charger->bat_temperature < bat_conf->charge_temp_min) {
        charger->port->pos_current_limit = 0;
        device_status_set_error(&dev_stat, ERR_BAT_CHG_UNDERTEMP);
        enter_state(charger, CHG_STATE_IDLE);
    }

    if (device_status_has_error(&dev_stat, ERR_BAT_OVERVOLTAGE)
        && charger->port->bus->voltage
               < (bat_conf->absolute_max_voltage - 0.5F) * charger->port->bus->series_multiplier)
    {
        device_status_clear_error(&dev_stat, ERR_BAT_OVERVOLTAGE);
    }

    if (charger->state != CHG_STATE_FOLLOWER && (uptime() - charger->time_last_ctrl_msg) <= 1) {
        enter_state(charger, CHG_STATE_FOLLOWER);
    }

    // state machine
    switch (charger->state) {
        case CHG_STATE_IDLE: {
            if ((charger->time_state_changed == CHARGER_TIME_NEVER
                 || ((uptime() - charger->time_state_changed) > bat_conf->time_limit_recharge
                     && charger->port->bus->voltage < dc_bus_sink_control_voltage(
                            charger->port->bus, bat_conf->recharge_voltage)))
                && charger->port->bus->voltage > dc_bus_sink_control_voltage(
                       charger->port->bus, bat_conf->absolute_min_voltage)
                && charger->bat_temperature < bat_conf->charge_temp_max - 1
                && charger->bat_temperature > bat_conf->charge_temp_min + 1)
            {
                charger->port->bus->sink_voltage_intercept =
                    bat_conf->topping_voltage
                    + bat_conf->temperature_compensation * (charger->bat_temperature - 25);
                charger->port->pos_current_limit = bat_conf->charge_current_max;
                charger->target_current_control = charger->port->pos_current_limit;
                charger->full = false;
                device_status_clear_error(&dev_stat, ERR_BAT_CHG_OVERTEMP);
                device_status_clear_error(&dev_stat, ERR_BAT_CHG_UNDERTEMP);
                device_status_clear_error(&dev_stat, ERR_BAT_OVERVOLTAGE);
                enter_state(charger, CHG_STATE_BULK);
            }
            break;
        }
        case CHG_STATE_BULK: {
            // continuously adjust voltage setting for temperature compensation
            charger->port->bus->sink_voltage_intercept =
                bat_conf->topping_voltage
                + bat_conf->temperature_compensation * (charger->bat_temperature - 25);

            if (charger->port->bus->voltage > dc_bus_sink_control_voltage(charger->port->bus, 0)) {
                charger->target_voltage_timer = 0;
                enter_state(charger, CHG_STATE_TOPPING);
            }
            break;
        }
        case CHG_STATE_TOPPING: {
            // continuously adjust voltage setting for temperature compensation
            charger->port->bus->sink_voltage_intercept =
                bat_conf->topping_voltage
                + bat_conf->temperature_compensation * (charger->bat_temperature - 25);

            // power sharing: multiple devices in parallel supply the same current
            charger->target_current_control = charger->port->current_filtered;

            if (charger->port->bus->voltage_filtered
                >= dc_bus_sink_control_voltage(charger->port->bus, 0) - 0.05F)
            {
                // battery is full if topping target voltage is still reached (i.e. sufficient
                // solar power available) and time limit or cut-off current reached
                if (charger->port->current_filtered < bat_conf->topping_cutoff_current
                    || charger->target_voltage_timer > bat_conf->topping_duration)
                {
                    charger->full = true;
                }
                charger->target_voltage_timer++;
            }
            else if (uptime() - charger->time_state_changed > 8 * 60 * 60) {
                // in topping phase already for 8 hours (i.e. not enough solar power available)
                // --> go back to bulk charging for the next day
                enter_state(charger, CHG_STATE_BULK);
            }

            if (charger->full) {
                charger->num_full_charges++;
                charger->discharged_Ah = 0; // reset coulomb counter

                if (bat_conf->equalization_enabled
                    && ((uptime() - charger->time_last_equalization) / (24 * 60 * 60)
                            >= bat_conf->equalization_trigger_days
                        || charger->num_deep_discharges - charger->deep_dis_last_equalization
                               >= bat_conf->equalization_trigger_deep_cycles))
                {
                    charger->port->bus->sink_voltage_intercept = bat_conf->equalization_voltage;
                    charger->port->pos_current_limit = bat_conf->equalization_current_limit;
                    enter_state(charger, CHG_STATE_EQUALIZATION);
                }
                else if (bat_conf->float_enabled) {
                    charger->port->bus->sink_voltage_intercept =
                        bat_conf->float_voltage
                        + bat_conf->temperature_compensation * (charger->bat_temperature - 25);
                    enter_state(charger, CHG_STATE_FLOAT);
                }
                else {
                    charger->port->pos_current_limit = 0;
                    enter_state(charger, CHG_STATE_IDLE);
                }
            }
            break;
        }
        case CHG_STATE_FLOAT: {
            // continuously adjust voltage setting for temperature compensation
            charger->port->bus->sink_voltage_intercept =
                bat_conf->float_voltage
                + bat_conf->temperature_compensation * (charger->bat_temperature - 25);

            charger->target_current_control = charger->port->current_filtered;

            if (charger->port->bus->voltage >= dc_bus_sink_control_voltage(charger->port->bus, 0)) {
                charger->time_target_voltage_reached = uptime();
            }

            if ((uptime() - charger->time_target_voltage_reached > bat_conf->float_recharge_time)
                && charger->port->bus->voltage_filtered < dc_bus_sink_control_voltage(
                       charger->port->bus, bat_conf->recharge_voltage))
            {
                // the battery was discharged: float voltage could not be reached anymore
                charger->port->pos_current_limit = bat_conf->charge_current_max;
                charger->full = false;
                // assumption: float does not harm the battery --> never go back to idle
                // (for Li-ion battery: disable float!)
                enter_state(charger, CHG_STATE_BULK);
            }
            break;
        }
        case CHG_STATE_EQUALIZATION: {
            // continuously adjust voltage setting for temperature compensation
            charger->port->bus->sink_voltage_intercept =
                bat_conf->equalization_voltage
                + bat_conf->temperature_compensation * (charger->bat_temperature - 25);

            charger->target_current_control = charger->port->current_filtered;

            // current or time limit for equalization reached
            if (uptime() - charger->time_state_changed > bat_conf->equalization_duration) {
                // reset triggers
                charger->time_last_equalization = uptime();
                charger->deep_dis_last_equalization = charger->num_deep_discharges;

                charger->discharged_Ah = 0; // reset coulomb counter again

                if (bat_conf->float_enabled) {
                    charger->port->bus->sink_voltage_intercept =
                        bat_conf->float_voltage
                        + bat_conf->temperature_compensation * (charger->bat_temperature - 25);
                    enter_state(charger, CHG_STATE_FLOAT);
                }
                else {
                    charger->port->pos_current_limit = 0;
                    enter_state(charger, CHG_STATE_IDLE);
                }
            }
            break;
        }
        case CHG_STATE_FOLLOWER: {
            if ((uptime() - charger->time_last_ctrl_msg) > 1) {
                // go back to normal state machine
                charger->port->pos_current_limit = bat_conf->charge_current_max;
                enter_state(charger, CHG_STATE_BULK);
            }
            else {
                // set current target as received from external device
                charger->port->pos_current_limit = charger->target_current_control;
                // set safety limit for voltage
                charger->port->bus->sink_voltage_intercept = bat_conf->absolute_max_voltage;
            }
            break;
        }
    }
}

void charger_init_terminal(struct charger *charger, struct bat_conf *bat)
{
    charger->port->bus->sink_voltage_intercept = bat->topping_voltage;
    charger->port->bus->src_voltage_intercept = bat->load_disconnect_voltage;

    charger->port->neg_current_limit = -bat->discharge_current_max;
    charger->port->pos_current_limit = bat->charge_current_max;

    /*
     * Negative sign for compensation of actual resistance
     *
     * droop_res is multiplied with number of series connected batteries to calculate control
     * voltage, so we need to divide by number of batteries here for correction
     */
    charger->port->bus->sink_droop_res =
        -bat->wire_resistance / (float)(charger->port->bus->series_multiplier);

    /*
     * In discharging direction also include battery internal resistance for current-compensation
     * of voltage setpoints
     */
    charger->port->bus->src_droop_res =
        -bat->wire_resistance / (float)(charger->port->bus->series_multiplier)
        - bat->internal_resistance;
}
