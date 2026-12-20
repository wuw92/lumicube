#pragma once

#include <stdbool.h>
#include "driver/i2c_master.h"

typedef enum {
    AUDIO_SFX_BOOT = 0,
    AUDIO_SFX_TAP,
    AUDIO_SFX_MODE,
    AUDIO_SFX_BRIGHT,
    AUDIO_SFX_SHUTDOWN,
} audio_sfx_id_t;

bool audio_sfx_init(i2c_master_bus_handle_t bus);
void audio_sfx_set_enabled(bool enabled);
void audio_sfx_play(audio_sfx_id_t id);
