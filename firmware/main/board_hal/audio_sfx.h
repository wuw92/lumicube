#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"

typedef enum {
    AUDIO_SFX_BOOT = 0,
    AUDIO_SFX_TAP,
    AUDIO_SFX_MODE,
    AUDIO_SFX_BRIGHT,
    AUDIO_SFX_SHUTDOWN,
} audio_sfx_id_t;

typedef struct {
    bool valid;
    float energy;          /* 0.0..1.0 smoothed ambient loudness above floor */
    float bass;            /* 0.0..1.0 low-frequency beat envelope */
    float pan;             /* -1.0 (left) .. +1.0 (right) dual-mic balance */
    float peak_pulse;      /* 0.0..1.0 transient clap/snap impulse */
    float blow;            /* 0.0..1.0 sustained wind/blow turbulence */
    int64_t last_active_us;/* timestamp of last sound above quiet threshold */
} audio_mic_state_t;

bool audio_sfx_init(i2c_master_bus_handle_t bus);
void audio_sfx_set_enabled(bool enabled);
void audio_sfx_play(audio_sfx_id_t id);
void audio_mic_get_state(audio_mic_state_t *out);
