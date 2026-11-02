# Copyright (c) The Libre Solar Project Contributors
# SPDX-License-Identifier: Apache-2.0

set(BOARD_ROOT ${CMAKE_SOURCE_DIR}/../..)
set(DTS_ROOT ${CMAKE_SOURCE_DIR}/../..)

#set(BOARD "native_posix")
#set(ZEPHYR_TOOLCHAIN_VARIANT "host")

cmake_minimum_required(VERSION 3.13.1)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})

project(libre_solar_charge_controller)
add_definitions(-DUNIT_TEST=1)

add_subdirectory(../../app/src build/app)

zephyr_include_directories(./src)
zephyr_include_directories(../../app/src)

zephyr_include_directories(../../../modules/thingset/src)

target_sources(app PRIVATE
        src/daq_stub.c
        src/tests_bat_charger.c
        src/tests_daq.c
        src/tests_dcdc.c
        src/tests_device_status.c
        src/tests_load.c
        src/tests_power_port.c
)

# determine git tag and commit hash for automatic firmware versioning
find_package(Git)
if(GIT_FOUND)
    execute_process(
        COMMAND ${GIT_EXECUTABLE} describe --long --dirty --tags
        OUTPUT_VARIABLE FIRMWARE_VERSION_ID
        OUTPUT_STRIP_TRAILING_WHITESPACE)
else()
    set(FIRMWARE_VERSION_ID "unknown")
endif()
add_definitions(-DFIRMWARE_VERSION_ID="${FIRMWARE_VERSION_ID}")
