/*
 * Copyright (c) The Libre Solar Project Contributors
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef BAT_CHARGER_H
#define BAT_CHARGER_H

/** @file
 *
 * @brief Battery and charger configuration and functions
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

#include "power_port.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CHARGER_TIME_NEVER INT32_MIN

/**
 * Battery cell types
 */
enum BatType
{
    /*
     * IMPORTANT: make sure to adjust also boards/Kconfig if enum is changed here!
     */
    BAT_TYPE_CUSTOM = 0, ///< Custom battery type
    BAT_TYPE_FLOODED,    ///< Old flooded (wet) lead-acid batteries
    BAT_TYPE_GEL,        ///< VRLA gel batteries (maintainance-free)
    BAT_TYPE_AGM,        ///< AGM batteries (maintainance-free)
    BAT_TYPE_LFP,        ///< LiFePO4 Li-ion batteries (3.3V nominal)
    BAT_TYPE_NMC,        ///< NMC/Graphite Li-ion batteries (3.7V nominal)
    BAT_TYPE_NMC_HV,     ///< NMC/Graphite High Voltage Li-ion batteries (3.7V nominal, 4.35 max)
};

/**
 * Battery configuration data
 *
 * Data will be initialized in battery_init depending on configured cell type in config.h.
 */
struct bat_conf
{
    /**
     * Nominal battery capacity or sum of parallel cells capacity (Ah)
     *
     * The nominal capacity is used for SOC calculation and definition of current limits.
     */
    float nominal_capacity;

    /**
     * Recharge voltage (V)
     *
     * Start charging again if voltage of fully charged battery drops below this threshold.
     *
     * Remark: Setting the value too close to the max voltage will cause more charging stress on
     * lithium based batteries.
     */
    float recharge_voltage;

    /**
     * Recharge time limit (sec)
     *
     * Start charging of previously fully charged battery earliest after this period of time.
     */
    uint32_t time_limit_recharge;

    /**
     * Absolute maximum voltage (V)
     *
     * Above this voltage the battery or loads might get damaged.
     */
    float absolute_max_voltage;

    /**
     * Absolute minimum voltage (V)
     *
     * Below this voltage the battery is considered damaged.
     */
    float absolute_min_voltage;

    /**
     * Maximum charge current in *CC/bulk* phase (A)
     *
     * Limits the current if the PCB allows more than the battery. (positive value)
     */
    float charge_current_max;

    /**
     * Maximum discharge current via load port (A)
     *
     * Limits the current if the PCB allows more than the battery. (positive value)
     */
    float discharge_current_max;

    /**
     * Maximum voltage in CV/absorption phase (V)
     *
     * Charger target voltage, switching from CC to CV at this voltage threshold.
     */
    float topping_voltage;

    /**
     * CV phase cut-off current limit (A)
     *
     * Constant voltage charging phase stopped if current is below this value.
     */
    float topping_cutoff_current;

    /**
     * CV phase cut-off time limit (s)
     *
     * After this time, CV charging is stopped independent of current.
     */
    uint32_t topping_duration;

    /**
     * Enable float/trickle charging
     *
     * Caution: Do not enable float charging for lithium-ion batteries
     */
    bool float_enabled;

    /**
     * Float voltage (V)
     *
     * Charger target voltage for float charging of lead-acid batteries
     */
    float float_voltage;

    /**
     * Float recharge time (s)
     *
     * If the float voltage is not reached anymore (e.g. because of lack of solar
     * input power) for this period of time, the charger state machine goes back
     * into CC/bulk charging mode.
     */
    uint32_t float_recharge_time;

    /**
     * Enable equalization charging
     *
     * Caution: Do not enable float charging for lithium-ion batteries
     */
    bool equalization_enabled;

    /**
     * Equalization voltage (V)
     *
     * Charger target voltage for equalization charging of lead-acid batteries
     */
    float equalization_voltage;

    /**
     * Equalization cut-off time limit (s)
     *
     * After this time, equalization charging is stopped.
     */
    uint32_t equalization_duration;

    /**
     * Equalization phase maximum current (A)
     *
     * The current of the charger is controlled to stay below this limit during equalization.
     */
    float equalization_current_limit;

    /**
     * Equalization trigger time interval (days)
     *
     * After passing specified amount of days, an equalization charge is triggered.
     */
    uint32_t equalization_trigger_days;

    /**
     * Equalization trigger deep-discharge cycles
     *
     * After specified number of deep discharges, an equalization charge is triggered.
     */
    uint32_t equalization_trigger_deep_cycles;

    /**
     * Load disconnect open circuit voltage (V)
     *
     * Load output is disabled if battery voltage is below this threshold.
     *
     * The voltage is current-compensated using the battery internal resistance:
     * threshold = load_disconnect_voltage + battery_current * internal_resistance
     *
     * (Remark: battery_current negative during discharge, internal_resistance positive)
     */
    float load_disconnect_voltage;

    /**
     * Load reconnect open circuit voltage (V)
     *
     * Re-enable the load only after charged beyond this value.
     *
     * The voltage is current-compensated using the battery internal resistance:
     * threshold = load_reconnect_voltage + battery_current * internal_resistance
     *
     * (Remark: battery_current positive during charge, internal_resistance positive)
     */
    float load_reconnect_voltage;

    /**
     * Battery internal resistance (Ohm)
     *
     * Resistance value for current-compensation of load switch voltage thresholds.
     *
     * The value must have a positive sign. Only resistance values leading to less than 10% voltage
     * drop at max. current are allowed.
     */
    float internal_resistance;

    /**
     * Resistance of wire between charge controller and battery (Ohm)
     *
     * Resistance value for current-compensation of charging voltages.
     *
     * The value must have a positive sign. Only resistance values leading to less than 3% voltage
     * loss at max. current are allowed.
     */
    float wire_resistance;

    /**
     * Open circuit voltage of full battery (V)
     *
     * Used for simple state of charge (SOC) algorithm.
     */
    float ocv_full;

    /**
     * Open circuit voltage of empty battery (V)
     *
     * Used for simple state of charge (SOC) algorithm.
     */
    float ocv_empty;

    /**
     * Maximum allowed charging temperature of the battery (°C)
     */
    float charge_temp_max;

    /**
     * Minimum allowed charging temperature of the battery (°C)
     */
    float charge_temp_min;

    /**
     * Maximum allowed discharging temperature of the battery (°C)
     */
    float discharge_temp_max;

    /**
     * Minimum allowed discharging temperature of the battery (°C)
     */
    float discharge_temp_min;

    /**
     * Voltage compensation based on battery temperature (mV/K/cell)
     *
     * Suggested value: -3 mV/K/cell
     */
    float temperature_compensation;
};

/**
 * Possible charger states
 *
 * Further information:
 * - https://en.wikipedia.org/wiki/IUoU_battery_charging
 * - https://batteryuniversity.com/learn/article/charging_the_lead_acid_battery
 */
enum ChargerState
{
    /**
     * Idle
     *
     * Initial state of the charge controller. If the solar voltage is high enough
     * and the battery is not full, bulk charging mode is started.
     */
    CHG_STATE_IDLE,

    /**
     * Bulk / CC / MPPT charging
     *
     * The battery is charged with maximum possible current (MPPT algorithm is
     * active) until the CV voltage limit is reached.
     */
    CHG_STATE_BULK,

    /**
     * Topping / CV / absorption charging
     *
     * Lead-acid batteries are charged for some time using a slightly higher charge
     * voltage. After a current cutoff limit or a time limit is reached, the charger
     * goes into float or equalization mode for lead-acid batteries or back into
     * Standby for Li-ion batteries.
     */
    CHG_STATE_TOPPING,

    /**
     * Float / trickle charging
     *
     * This mode is kept forever for a lead-acid battery and keeps the battery at
     * full state of charge. If too much power is drawn from the battery, the
     * charger switches back into CC / bulk charging mode.
     */
    CHG_STATE_FLOAT,

    /**
     * Equalization charging
     *
     * This mode is only used for lead-acid batteries after several deep-discharge
     * cycles or a very long period of time with no equalization. Voltage is
     * increased to 15V or above, so care must be taken for the other system
     * components attached to the battery. (currently, no equalization charging is
     * enabled in the software)
     */
    CHG_STATE_EQUALIZATION,

    /**
     * Parallel operation of multiple converters
     *
     * This mode is enabled if the device receives commands from an external controller with
     * higher priority on the CAN bus. The device goes in current control modes and tries to
     * match the current of the other controller.
     */
    CHG_STATE_FOLLOWER,
};

/**
 * Charger configuration and battery state
 */
struct charger
{
    /**
     * Power port of the battery
     */
    struct power_port *port;

    /**
     * Current charger state (see enum ChargerState)
     */
    uint32_t state;

    /**
     * Battery temperature (°C) from ext. temperature sensor (if existing)
     */
    float bat_temperature;

    /**
     * Flag to indicate if external temperature sensor was detected
     */
    bool ext_temp_sensor;

    /**
     * Estimated usable capacity (Ah) based on coulomb counting
     */
    float usable_capacity;

    /**
     * Coulomb counter for SOH calculation
     */
    float discharged_Ah;

    /**
     * Number of full charge cycles
     */
    uint16_t num_full_charges;

    /**
     * Number of deep-discharge cycles
     */
    uint16_t num_deep_discharges;

    /**
     * State of Charge (%)
     */
    uint16_t soc;

    /**
     * State of Health (%)
     */
    uint16_t soh;

    /**
     * Timestamp of last state change
     */
    time_t time_state_changed;

    /**
     * Last time the CV limit was reached
     */
    time_t time_target_voltage_reached;

    /**
     * Counts the number of seconds during which the target voltage of current charging phase was
     * reached.
     */
    uint32_t target_voltage_timer;

    /**
     * Timestamp after finish of last equalization charge
     */
    time_t time_last_equalization;

    /**
     * Deep discharge counter value after last equalization
     */
    uint32_t deep_dis_last_equalization;

    /**
     * Flag to indicate if battery was fully charged
     */
    bool full;

    /**
     * Flag to indicate if battery was completely discharged
     */
    bool empty;

    /**
     * Last time a control message from external device was received
     */
    time_t time_last_ctrl_msg;

    /**
     * Target current of the converter if operating in follower mode (received from external
     * converter with higher priority via CAN)
     */
    float target_current_control;
};

/**
 * Initialize charger struct
 *
 * @param charger Charger
 * @param port Power port of the battery
 */
void charger_init(struct charger *charger, struct power_port *port);

/**
 * Detect if two batteries are connected in series (12V/24V auto-detection)
 *
 * @param charger Charger
 * @param bat Battery configuration
 */
void charger_detect_num_batteries(struct charger *charger, struct bat_conf *bat);

/**
 * Discharging control update (for load output), should be called once per second
 *
 * @param charger Charger
 * @param bat_conf Battery configuration
 */
void charger_discharge_control(struct charger *charger, struct bat_conf *bat_conf);

/**
 * Charger state machine update, should be called once per second
 *
 * @param charger Charger
 * @param bat_conf Battery configuration
 */
void charger_charge_control(struct charger *charger, struct bat_conf *bat_conf);

/**
 * SOC estimation
 *
 * Must be called exactly once per second, otherwise SOC calculation gets wrong.
 *
 * @param charger Charger
 * @param bat_conf Battery configuration
 */
void charger_update_soc(struct charger *charger, struct bat_conf *bat_conf);

/**
 * Initialize terminal and dc bus for battery connection
 *
 * @param charger Charger
 * @param bat Configuration to be used for terminal setpoints
 */
void charger_init_terminal(struct charger *charger, struct bat_conf *bat);

/**
 * Basic initialization of battery configuration
 *
 * Configures battery based on settings defined in config.h and initializes
 * bat_user with same values
 *
 * @param bat Battery configuration that should be initialized
 * @param type Battery type, one of enum BatType (declared as int instead of enum BatType because
 *             configuration via Kconfig symbol cannot handle enums)
 * @param num_cells Number of cells (e.g. 6 for 12V lead-acid battery)
 * @param nominal_capacity Nominal capacity (Ah)
 */
void battery_conf_init(struct bat_conf *bat, int type, int num_cells, float nominal_capacity);

/**
 * Checks battery user settings for plausibility
 */
bool battery_conf_check(struct bat_conf *bat);

/**
 * Overwrites battery settings (config should be checked first)
 *
 * Settings specified in bat_user will be copied to actual battery_t,
 * if suggested updates are valid (includes plausibility check!)
 *
 * @param source Source configuration
 * @param destination Destination configuration
 * @param charger Charger to be reset if the capacity changed (can be NULL)
 */
void battery_conf_overwrite(struct bat_conf *source, struct bat_conf *destination,
                            struct charger *charger);

/**
 * Checks if incoming configuration is different to current configuration
 *
 * Returns true if changed
 */
bool battery_conf_changed(struct bat_conf *a, struct bat_conf *b);

#ifdef __cplusplus
}
#endif

#endif /* BAT_CHARGER_H */
