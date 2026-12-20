#pragma once

#include "audio_sfx.h"

typedef struct {
    float floor_rms, sustained_wind;
    float dc[2], low[2], bass[2], mid[2];
    audio_mic_state_t state;
} mic_analysis_t;

#define MIC_ANALYSIS_INIT { .floor_rms = 80.0f }

/* Interleaved 16 kHz stereo PCM. */
audio_mic_state_t mic_analyze(mic_analysis_t *detector, const int16_t *pcm, int frames);
