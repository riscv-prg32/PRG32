#include "prg32.h"

/* Phase D board check of increment 5: an AUDIO block with an 8-bit and a
 * 16-bit looped, interpolated sample (pcm16_probe.json). The cartridge build
 * requires the audio_pcm16 feature for it. At init both samples start for
 * 2 s; their channels and the free voices are kept in save slot 0. */

typedef struct {
    uint32_t magic;      /* 'P16P' */
    int32_t channel8;
    int32_t channel16;
    uint32_t free_voices;
    uint32_t dropped;
} pcm16_probe_record_t;

static pcm16_probe_record_t rec;
static uint32_t frames;

void pcm16_probe_init(void) {
    rec.magic = 0x50363150u;
    rec.channel8 = prg32_audio_play_sample(0, 160, 1024);
    rec.channel16 = prg32_audio_play_sample(1, 160, 1536);
    rec.free_voices = prg32_audio_free_voices();
    rec.dropped = prg32_audio_loss_count(PRG32_AUDIO_LOSS_DROPPED);
    prg32_save_write(0, 1, &rec, sizeof(rec));
}

void pcm16_probe_update(void) {
    if (++frames == 120) {
        prg32_audio_stop_all();
    }
}

void pcm16_probe_draw(void) {
    prg32_gfx_clear(0);
    prg32_gfx_text8(8, 8, "PCM16 PROBE", 0xffff, 0);
}
