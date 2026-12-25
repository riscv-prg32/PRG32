set(PRG32_DISPLAY_SRC "prg32_display_ili9341.c")
set(PRG32_PRIV_REQUIRES
    driver
    esp_timer
    esp_wifi
    esp_http_server
    esp_http_client
    esp_event
    esp_netif
    esp_driver_uart
    esp_adc
    nvs_flash
    json
    spi_flash
    mbedtls
)

if(IDF_TARGET STREQUAL "esp32c3")
    list(APPEND PRG32_PRIV_REQUIRES esp_websocket_client esp_eth lwip)
endif()

if(IDF_TARGET STREQUAL "esp32c6")
    # esp_eth serves QEMU multiplayer in the QEMU ESP32-C6 build
    # (CONFIG_PRG32_DISPLAY_QEMU_RGB). Requirements cannot depend on Kconfig,
    # so board builds list it too; the linker drops its unused code.
    list(APPEND PRG32_PRIV_REQUIRES esp_websocket_client mdns esp_driver_usb_serial_jtag lwip esp_eth)
endif()

if(IDF_TARGET STREQUAL "esp32p4")
    # ESP32-P4 bring-up: the protocol runs on UART0. esp_mm holds the cache
    # maintenance of prg32_port.c. The network runs through the ESP32-C6
    # companion chip (ESP-Hosted, see idf_component.yml): esp_wifi resolves
    # to esp_wifi_remote, and the Store, scores, and multiplayer use it.
    # esp_eth: the DEV-KIT's wired Ethernet (prg32_ethernet.c).
    # usb and espressif__usb_host_hid: the USB Host Library and its HID class
    # driver, for USB game controllers, keyboards, and mice (prg32_usb_hid.c,
    # CONFIG_PRG32_USB_HID).
    # The manifest says `require: no`, so the HID driver is named here.
    # fatfs, sdmmc and esp_driver_sdmmc: the microSD card (prg32_sd.c,
    # CONFIG_PRG32_SD_CARD); ESP-Hosted already uses the SDMMC host's slot 1.
    # esp_lcd and espressif__esp_lcd_lt8912b: the MIPI-DSI bus and the
    # LT8912B DSI-to-HDMI bridge (prg32_display_lt8912b.c,
    # CONFIG_PRG32_DISPLAY_LT8912B, profiles waveshare_none_esp32p4devkit_lt8912b_es8311 and
    # olimex_none_esp32p4pc_lt8912b_es8311). esp_driver_usb_serial_jtag: the device protocol on
    # the chip's USB Serial/JTAG port (CONFIG_PRG32_PROTOCOL_USB_SERIAL_JTAG,
    # profile olimex_none_esp32p4pc_lt8912b_es8311). Requirements cannot depend on Kconfig, so
    # every ESP32-P4 build lists them.
    list(APPEND PRG32_PRIV_REQUIRES esp_mm esp_eth esp_websocket_client lwip mdns
         usb espressif__usb_host_hid fatfs sdmmc esp_driver_sdmmc
         esp_lcd espressif__esp_lcd_lt8912b esp_driver_usb_serial_jtag)
endif()

if(CONFIG_PRG32_DISPLAY_QEMU_RGB)
    set(PRG32_DISPLAY_SRC "prg32_display_qemu_rgb.c" "prg32_qemu_rgb_panel.c")
endif()

# The LT8912B HDMI output exists only on the ESP32-P4 (Kconfig hides it from
# the other targets), so it is chosen by Kconfig, never by IDF_TARGET.
if(CONFIG_PRG32_DISPLAY_LT8912B)
    set(PRG32_DISPLAY_SRC "prg32_display_lt8912b.c" "prg32_scaled_rows.c")
endif()

idf_component_register(
    SRCS
        "prg32_abi_exports.c"
        "prg32_abi_table.c"
        "prg32_audio.c"
        "prg32_audio_selftest_report.c"
        "prg32_audio_stress_report.c"
        "prg32_key_request.c"
        "assets/prg32_splash_logo.c"
        "prg32_bands.c"
        "prg32_cart.c"
        "prg32_console.c"
        "prg32_controller.c"
        "prg32_debug_overlay.c"
        "prg32_diag.c"
        "prg32_ethernet.c"
        "prg32_http_games.c"
        "prg32_http_scores.c"
        "prg32_framebuffer.c"
        "prg32_gfx_common.c"
        "prg32_gfx_sync.c"
        ${PRG32_DISPLAY_SRC}
        "prg32_hid_descriptor.c"
        "prg32_hid_gamepad.c"
        "prg32_hid_keyboard.c"
        "prg32_hid_mouse.c"
        "prg32_input.c"
        "prg32_input_common.c"
        "prg32_joystick_digital.c"
        "prg32_joystick_analog.c"
        "prg32_keyboard.c"
        "prg32_led.c"
        "prg32_memory.c"
        "prg32_metrics.c"
        "prg32_performance.c"
        "prg32_platform.c"
        "prg32_port.c"
        "prg32_present.c"
        "prg32_random.c"
        "prg32_multiplayer.c"
        "prg32_multiplayer_wire.c"
        "prg32_qemu_input.c"
        "prg32_sprite.c"
        "prg32_setup_multiplayer.c"
        "prg32_setup_store.c"
        "prg32_splash.c"
        "prg32_save.c"
        "prg32_sd.c"
        "prg32_sd_names.c"
        "prg32_settings.c"
        "prg32_storage.c"
        "prg32_store.c"
        "prg32_system.c"
        "prg32_tile.c"
        "prg32_usb_hid.c"
        "prg32_usb_protocol.c"
        "prg32_web.c"
        "prg32_wifi.c"
        "prg32_debug.c"
    INCLUDE_DIRS "include"
    REQUIRES prg32_audio
    PRIV_INCLUDE_DIRS "../../main"
    PRIV_REQUIRES ${PRG32_PRIV_REQUIRES}
)

# The per-pixel loops run for every frame; the rest of the firmware keeps the
# project's -Og (docs/software/display_presentation.md#frame-time).
set_source_files_properties(
    "prg32_framebuffer.c"
    "prg32_gfx_common.c"
    "prg32_gfx_sync.c"
    "prg32_sprite.c"
    "prg32_tile.c"
    ${PRG32_DISPLAY_SRC}
    PROPERTIES COMPILE_OPTIONS "-O2"
)
