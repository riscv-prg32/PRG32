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
            elseif(PRG32_LINE MATCHES "^CONFIG_PRG32_PIN_PROFILE_(BREADBOARD1|BREADBOARD2|PCB1|PRG32_PAD|P4DEVKIT1|P4DEVKIT1_ILI9341|P4DEVKIT1_LT8912B|P4PC_OLIMEX_HDMI)=y$" AND NOT PRG32_AUTOPROFILE)
                # An sdkconfig written before 2026-12-17 may name its
                # profile only by an old choice symbol; mapped below.
                string(TOLOWER "${CMAKE_MATCH_1}" PRG32_AUTOPROFILE)
                set(PRG32_IS_CUSTOM FALSE)
            endif()
        endforeach()
    endforeach()

    # Former profile names, and the profile ID each one builds now
    # (prg32/utilities/pin_profiles.py PIN_PROFILE_ALIASES; the choice
    # symbol of prg32-pad reads prg32_pad).
    set(PRG32_FORMER_NAMES
        "breadboard1=prg32_breadboard1_esp32c6devkit_ili9341_max98357a"
        "breadboard2=prg32_breadboard2_esp32c6devkit_ili9341_max98357a"
        "pcb1=prg32_pcb1_esp32c6devkit_ili9341_max98357a"
        "prg32-pad=prg32_pad_esp32c6devkit_ili9341_max98357a"
        "prg32_pad=prg32_pad_esp32c6devkit_ili9341_max98357a"
        "p4devkit1=waveshare_none_esp32p4devkit_ili9341_es8311"
        "p4devkit1_ili9341=waveshare_none_esp32p4devkit_ili9341_es8311"
        "p4devkit1_lt8912b=waveshare_none_esp32p4devkit_lt8912b_es8311"
        "p4pc_olimex_hdmi=olimex_none_esp32p4pc_lt8912b_es8311")
    foreach(PRG32_FORMER ${PRG32_FORMER_NAMES})
        string(REPLACE "=" ";" PRG32_FORMER_PAIR "${PRG32_FORMER}")
        list(GET PRG32_FORMER_PAIR 0 PRG32_FORMER_OLD)
        list(GET PRG32_FORMER_PAIR 1 PRG32_FORMER_NEW)
        if(PRG32_AUTOPROFILE STREQUAL PRG32_FORMER_OLD)
            set(PRG32_AUTOPROFILE "${PRG32_FORMER_NEW}")
        endif()
    endforeach()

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
# The board field of a profile ID (brand_carrier_board_video_audio) names the
# chip: esp32p4devkit and esp32p4pc are ESP32-P4 boards.
if(IDF_TARGET STREQUAL "esp32p4" AND
   NOT (CONFIG_PRG32_PIN_PROFILE_CUSTOM OR
        CONFIG_PRG32_DEFAULT_PIN_PROFILE MATCHES "^[a-z0-9]+_[a-z0-9]+_esp32p4[a-z0-9]*_[a-z0-9]+_[a-z0-9]+$"))
    message(FATAL_ERROR
        "\n=================================================================\n"
        "ERROR: ESP32-P4 builds need an ESP32-P4 pin profile.\n"
        "  python3 -m prg32 esp32p4 build --pin-profile waveshare_none_esp32p4devkit_ili9341_es8311\n"
        "The ESP32-C6 profiles (prg32_*_esp32c6devkit_*, may_*_esp32c6devkit_*) do not apply.\n"
        "=================================================================\n"
    )
endif()

if(NOT IDF_TARGET STREQUAL "esp32p4" AND
   SDKCONFIG_DEFAULTS MATCHES "sdkconfig\\.pins\\.[a-z0-9]+_[a-z0-9]+_esp32p4")
    message(FATAL_ERROR
        "\nThe ESP32-P4 pin profile names GPIOs that ${IDF_TARGET} does not have.\n"
        "Build it for the ESP32-P4: python3 -m prg32 esp32p4 build -p waveshare_none_esp32p4devkit_ili9341_es8311\n")
endif()

if(IDF_TARGET STREQUAL "esp32c6" AND NOT CONFIG_PRG32_PINS_CONFIGURED)
    message(FATAL_ERROR
        "\n=================================================================\n"
        "ERROR: No PRG32 hardware pin profile configured!\n"
        "Pins are no longer defaulted in Kconfig.\n"
        "Specify a pin profile when building, e.g.:\n"
        "  python3 -m prg32 esp32c6 build --pin-profile prg32_breadboard1_esp32c6devkit_ili9341_max98357a\n"
        "Or include a pin profile in SDKCONFIG_DEFAULTS:\n"
        "  -D SDKCONFIG_DEFAULTS=\"...;profiles/sdkconfig.pins.prg32_breadboard1_esp32c6devkit_ili9341_max98357a\"\n"
        "Or select Custom in idf.py menuconfig.\n"
        "=================================================================\n"
    )
endif()
