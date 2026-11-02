# SPDX-License-Identifier: Apache-2.0

zephyr_include_directories(.)

target_sources(app PRIVATE
        bat_charger.c
        daq.c
        device_status.c
        dcdc.c
        hardware.c
        leds.c
        load.c
        main.c
        power_port.c
        pwm_switch.c
        setup.c
)

target_sources_ifdef(CONFIG_UEXT_OLED_DISPLAY app PRIVATE oled.c oled_font.c)

if(${CONFIG_CUSTOM_DATA_OBJECTS_FILE})
    target_sources(app PRIVATE data_objects_custom.c)
else()
    target_sources(app PRIVATE data_objects.c)
endif()

# Using this option enables user-specific customization of the firmware. The
# custom subfolder should have its own CMakeLists.txt file.
if(${CONFIG_CUSTOMIZATION})
    add_subdirectory(custom build/custom)
endif()
