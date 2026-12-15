cmake_minimum_required(VERSION 3.16)

set(PRG32_FIRMWARE_VERSION_FALLBACK "0.0.0-dev")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" describe --tags --dirty --always
        WORKING_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}"
        OUTPUT_VARIABLE PRG32_FIRMWARE_VERSION
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
    )
endif()
if(NOT PRG32_FIRMWARE_VERSION)
    set(PRG32_FIRMWARE_VERSION "${PRG32_FIRMWARE_VERSION_FALLBACK}")
endif()
set(PROJECT_VER "${PRG32_FIRMWARE_VERSION}")

set(EXTRA_CONFIGS "")
if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/profiles/sdkconfig.defaults.local")
    set(EXTRA_CONFIGS "${CMAKE_CURRENT_LIST_DIR}/profiles/sdkconfig.defaults.local")
endif()

if(NOT DEFINED SDKCONFIG_DEFAULTS AND NOT DEFINED ENV{SDKCONFIG_DEFAULTS})
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
        set(SDKCONFIG_DEFAULTS "sdkconfig.defaults")
    else()
        set(SDKCONFIG_DEFAULTS "profiles/sdkconfig.defaults")
    endif()
elseif(DEFINED SDKCONFIG_DEFAULTS AND SDKCONFIG_DEFAULTS STREQUAL "sdkconfig.defaults" AND NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults")
    set(SDKCONFIG_DEFAULTS "profiles/sdkconfig.defaults")
endif()

# A board build without a pin profile in its defaults takes the one recorded
# in its own or the ESP32-C6 build's sdkconfig. QEMU builds take none: their
# pins are all -1 (main/prg32_config.h) and no pin profile is selected.
if(NOT SDKCONFIG_DEFAULTS MATCHES "sdkconfig\\.pins\\." AND
   NOT SDKCONFIG_DEFAULTS MATCHES "sdkconfig\\.defaults\\.qemu")
    set(PRG32_CANDIDATE_SDKCONFIGS "")
    if(EXISTS "${CMAKE_CURRENT_BINARY_DIR}/sdkconfig")
        list(APPEND PRG32_CANDIDATE_SDKCONFIGS "${CMAKE_CURRENT_BINARY_DIR}/sdkconfig")
    elseif(EXISTS "${CMAKE_CURRENT_LIST_DIR}/build-esp32c6/sdkconfig")
        list(APPEND PRG32_CANDIDATE_SDKCONFIGS "${CMAKE_CURRENT_LIST_DIR}/build-esp32c6/sdkconfig")
    elseif(EXISTS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig")
        list(APPEND PRG32_CANDIDATE_SDKCONFIGS "${CMAKE_CURRENT_LIST_DIR}/sdkconfig")
    endif()

    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/profiles/sdkconfig.defaults.local")
        list(APPEND PRG32_CANDIDATE_SDKCONFIGS "${CMAKE_CURRENT_LIST_DIR}/profiles/sdkconfig.defaults.local")
    endif()

    set(PRG32_IS_CUSTOM FALSE)
    set(PRG32_AUTOPROFILE "")
    foreach(PRG32_CANDIDATE_FILE ${PRG32_CANDIDATE_SDKCONFIGS})
        file(STRINGS "${PRG32_CANDIDATE_FILE}" PRG32_SDK_LINES)
        foreach(PRG32_LINE ${PRG32_SDK_LINES})
            if(PRG32_LINE STREQUAL "CONFIG_PRG32_PIN_PROFILE_CUSTOM=y")
                set(PRG32_IS_CUSTOM TRUE)
            elseif(PRG32_LINE MATCHES "^CONFIG_PRG32_DEFAULT_PIN_PROFILE=\"([^\"]+)\"")
                set(PRG32_AUTOPROFILE "${CMAKE_MATCH_1}")
                set(PRG32_IS_CUSTOM FALSE)
            elseif(PRG32_LINE STREQUAL "CONFIG_PRG32_PIN_PROFILE_BREADBOARD1=y" AND NOT PRG32_AUTOPROFILE)
                set(PRG32_AUTOPROFILE "breadboard1")
                set(PRG32_IS_CUSTOM FALSE)
            elseif(PRG32_LINE STREQUAL "CONFIG_PRG32_PIN_PROFILE_BREADBOARD2=y" AND NOT PRG32_AUTOPROFILE)
                set(PRG32_AUTOPROFILE "breadboard2")
                set(PRG32_IS_CUSTOM FALSE)
            elseif(PRG32_LINE STREQUAL "CONFIG_PRG32_PIN_PROFILE_PCB1=y" AND NOT PRG32_AUTOPROFILE)
                set(PRG32_AUTOPROFILE "pcb1")
                set(PRG32_IS_CUSTOM FALSE)
            elseif(PRG32_LINE STREQUAL "CONFIG_PRG32_PIN_PROFILE_P4DEVKIT1_ILI9341=y" AND NOT PRG32_AUTOPROFILE)
                set(PRG32_AUTOPROFILE "p4devkit1_ili9341")
                set(PRG32_IS_CUSTOM FALSE)
            elseif(PRG32_LINE STREQUAL "CONFIG_PRG32_PIN_PROFILE_P4DEVKIT1_LT8912B=y" AND NOT PRG32_AUTOPROFILE)
                set(PRG32_AUTOPROFILE "p4devkit1_lt8912b")
                set(PRG32_IS_CUSTOM FALSE)
            elseif(PRG32_LINE STREQUAL "CONFIG_PRG32_PIN_PROFILE_P4PC_OLIMEX_HDMI=y" AND NOT PRG32_AUTOPROFILE)
                set(PRG32_AUTOPROFILE "p4pc_olimex_hdmi")
                set(PRG32_IS_CUSTOM FALSE)
            elseif(PRG32_LINE STREQUAL "CONFIG_PRG32_PIN_PROFILE_P4DEVKIT1=y" AND NOT PRG32_AUTOPROFILE)
                # The name of p4devkit1_ili9341 before 2026-12-13.
                set(PRG32_AUTOPROFILE "p4devkit1_ili9341")
                set(PRG32_IS_CUSTOM FALSE)
            elseif(PRG32_LINE STREQUAL "CONFIG_PRG32_PIN_PROFILE_PRG32_PAD=y" AND NOT PRG32_AUTOPROFILE)
                set(PRG32_AUTOPROFILE "prg32-pad")
                set(PRG32_IS_CUSTOM FALSE)
            endif()
        endforeach()
    endforeach()

    # An sdkconfig written before 2026-12-13 names p4devkit1, now
    # p4devkit1_ili9341 (prg32/utilities/pin_profiles.py PIN_PROFILE_ALIASES).
    if(PRG32_AUTOPROFILE STREQUAL "p4devkit1")
        set(PRG32_AUTOPROFILE "p4devkit1_ili9341")
    endif()

    if(NOT PRG32_IS_CUSTOM AND PRG32_AUTOPROFILE AND NOT PRG32_AUTOPROFILE STREQUAL "none")
        set(PRG32_PROFILE_FILE "${CMAKE_CURRENT_LIST_DIR}/profiles/sdkconfig.pins.${PRG32_AUTOPROFILE}")
        if(EXISTS "${PRG32_PROFILE_FILE}")
            set(SDKCONFIG_DEFAULTS "${SDKCONFIG_DEFAULTS};${PRG32_PROFILE_FILE}")
        endif()
    endif()
endif()

if(EXTRA_CONFIGS AND NOT SDKCONFIG_DEFAULTS MATCHES "sdkconfig\\.defaults\\.local")
    if(DEFINED ENV{SDKCONFIG_DEFAULTS})
        set(SDKCONFIG_DEFAULTS "$ENV{SDKCONFIG_DEFAULTS};${EXTRA_CONFIGS}")
    else()
        set(SDKCONFIG_DEFAULTS "${SDKCONFIG_DEFAULTS};${EXTRA_CONFIGS}")
    endif()
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(PRG32)

idf_build_set_property(
    COMPILE_DEFINITIONS
    "PRG32_FIRMWARE_VERSION=\"${PRG32_FIRMWARE_VERSION}\""
    APPEND
)

# QEMU ESP32-C6 build: Espressif QEMU's esp32c6 machine maps the OpenCores
# Ethernet MAC at 0x600CD000 (the ESP32-C3 EMAC address) on interrupt source 0,
# ETS_WIFI_MAC_INTR_SOURCE (hw/riscv/esp32c6.c). ESP-IDF's openeth driver has
# no ESP32-C6 names for them, so give them to esp_eth here. Board builds never
# enable CONFIG_ETH_USE_OPENETH.
if(IDF_TARGET STREQUAL "esp32c6" AND CONFIG_ETH_USE_OPENETH)
    idf_component_get_property(prg32_esp_eth_lib esp_eth COMPONENT_LIB)
    target_compile_definitions(${prg32_esp_eth_lib} PRIVATE
        DR_REG_EMAC_BASE=0x600CD000
        ETS_ETH_MAC_INTR_SOURCE=ETS_WIFI_MAC_INTR_SOURCE)
endif()

# ESP32-P4 board builds (Phase B bring-up) take an ESP32-P4 pin profile; the
# ESP32-C6 profiles name GPIOs of another chip. Kconfig hides the P4 profile
# from other targets, so the reverse cannot happen.
if(IDF_TARGET STREQUAL "esp32p4" AND
   NOT (CONFIG_PRG32_PIN_PROFILE_P4DEVKIT1_ILI9341 OR CONFIG_PRG32_PIN_PROFILE_P4DEVKIT1_LT8912B OR
        CONFIG_PRG32_PIN_PROFILE_P4PC_OLIMEX_HDMI OR CONFIG_PRG32_PIN_PROFILE_CUSTOM))
    message(FATAL_ERROR
        "\n=================================================================\n"
        "ERROR: ESP32-P4 builds need an ESP32-P4 pin profile.\n"
        "  python3 -m prg32 esp32p4 build --pin-profile p4devkit1_ili9341\n"
        "The ESP32-C6 profiles (breadboard1, breadboard2, pcb1, prg32-pad) do not apply.\n"
        "=================================================================\n"
    )
endif()

if(NOT IDF_TARGET STREQUAL "esp32p4" AND SDKCONFIG_DEFAULTS MATCHES "sdkconfig\\.pins\\.p4")
    message(FATAL_ERROR
        "\nThe ESP32-P4 pin profile names GPIOs that ${IDF_TARGET} does not have.\n"
        "Build it for the ESP32-P4: python3 -m prg32 esp32p4 build -p p4devkit1_ili9341\n")
endif()

if(IDF_TARGET STREQUAL "esp32c6" AND NOT CONFIG_PRG32_PINS_CONFIGURED)
    message(FATAL_ERROR
        "\n=================================================================\n"
        "ERROR: No PRG32 hardware pin profile configured!\n"
        "Pins are no longer defaulted in Kconfig.\n"
        "Specify a pin profile when building, e.g.:\n"
        "  python3 -m prg32 esp32c6 build --pin-profile breadboard1\n"
        "Or include a pin profile in SDKCONFIG_DEFAULTS:\n"
        "  -D SDKCONFIG_DEFAULTS=\"...;profiles/sdkconfig.pins.breadboard1\"\n"
        "Or select Custom in idf.py menuconfig.\n"
        "=================================================================\n"
    )
endif()
