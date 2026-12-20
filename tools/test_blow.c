#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "mic_analysis.h"
#include "flame.h"

static uint16_t fb[480 * 480];
static flame_state_t flame;

int main(void) {
    unsigned seed = 42;
    for (int test = 0; test < 6; ++test) {
        mic_analysis_t detector = MIC_ANALYSIS_INIT;
        flame_init(&flame);
        for (int k = 0; k < 36; ++k) {
            int16_t pcm[512];
            for (int i = 0; i < 512; ++i) {
                seed = seed * 1664525u + 1013904223u;
                float noise = (int)(seed >> 24) - 128;
                float t = (k * 256 + i / 2) * (6.2831853f / 16000);
                float wind_low  = 450 * sinf(150 * t) + noise;
                float wind_hiss = noise * 6.0f; /* broadband breath turbulence past ES7210 HPF */
                switch (test) {
                    case 0: pcm[i] = (int16_t)noise; break;
                    case 1: pcm[i] = (int16_t)(1200 * sinf(180 * t) + 600 * sinf(540 * t) + noise * 0.5f); break;
                    case 2: pcm[i] = k < 3 ? (int16_t)(10 * wind_low) : 0; break;
                    case 3: pcm[i] = k < 16 ? (int16_t)wind_low : 0; break;
                    case 4: pcm[i] = k < 16 ? (int16_t)((i & 1) ? -wind_low : wind_low) : 0; break;
                    default: pcm[i] = k < 16 ? (int16_t)wind_hiss : 0; break;
                }
            }
            audio_mic_state_t state = mic_analyze(&detector, pcm, 256);
            if (k == 15 && test >= 3) assert(state.blow > 0.7f);
            if (k % 3 == 2) {
                flame_input_t in = { .mic_blow = state.blow, .mic_energy = state.energy };
                flame_step_and_render(&flame, fb, 0.048f, k * 0.016f, &in);
            }
        }
        assert((flame.mode == FLAME_STATE_EXTINGUISHED) == (test >= 3));
        flame_input_t tap = { .tap_trigger = true };
        flame_step_and_render(&flame, fb, 0.05f, 0.6f, &tap);
        assert(flame.mode == FLAME_STATE_BURNING);
    }
    puts("PASS: noise, voiced speech, clap, low-band buffet, out-of-phase wind, broadband breath hiss, tap ignite");
}
