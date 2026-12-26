set(PRG32_AUDIO_PRIV_REQUIRES driver freertos esp_timer)
if(IDF_TARGET STREQUAL "esp32p4")
    # Onboard ES8311 codec of the ESP32-P4 DEV-KIT (audio_es8311.c).
    list(APPEND PRG32_AUDIO_PRIV_REQUIRES espressif__es8311)
endif()

idf_component_register(
    SRCS
        "audio.c"
        "audio_assets.c"
        "audio_es8311.c"
        "audio_i2s.c"
        "audio_mixer.c"
        "audio_mod.c"
        "audio_schedule.c"
        "audio_selftest.c"
        "audio_selftest_data.c"
        "audio_stress.c"
        "audio_synth.c"
        "audio_tracker.c"
        "audio_uda1334.c"
        "prg32_i2c_bus.c"
        "prg32_qemu_audio.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "."
    PRIV_REQUIRES ${PRG32_AUDIO_PRIV_REQUIRES}
    # The audio self-test's data (Phase D increment 16): two AUD0 blocks and
    # three MOD songs (the EFx song since increment 19), copies of golden
    # outputs (selftest/README.md).
    EMBED_FILES
        "selftest/bachdemo.aud0"
        "selftest/blackjack.aud0"
        "selftest/mod_demo.mod"
        "selftest/mod8_song.mod"
        "selftest/modfunk_song.mod"
)

if(CONFIG_PRG32_AUDIO_RENDER_O2)
    # docs/software/audio_engine.md#optimized-render-loops
    set_source_files_properties("audio_mixer.c" "audio_synth.c"
        PROPERTIES COMPILE_OPTIONS "-O2")
endif()
