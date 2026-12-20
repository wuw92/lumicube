#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "mic_analysis.h"
#include "flame.h"

static uint16_t fb[480 * 480];
static flame_state_t flame;

int main(void) {
    unsigned seed = 42;
    for (int test = 0; test < 5; ++test) {
        mic_analysis_t detector = MIC_ANALYSIS_INIT;
        flame_init(&flame);
        for (int k = 0; k < 36; ++k) {
            int16_t pcm[512];
            for (int i = 0; i < 512; ++i) {
                seed = seed * 1664525u + 1013904223u;
                float noise = (int)(seed >> 24) - 128;
                float t = (k * 256 + i / 2) * (6.2831853f / 16000);
                float wind = 450 * sinf(66 * t) + noise;
                switch (test) {
                    case 0: pcm[i] = noise; break;
                    case 1: pcm[i] = 1200 * sinf(135 * t) + 600 * sinf(405 * t) + noise; break;
                    case 2: pcm[i] = k < 3 ? 12 * wind : 0; break;
                    case 3: pcm[i] = k < 16 ? wind : 0; break;
                    default: pcm[i] = k < 16 ? ((i & 1) ? -wind : wind) : 0; break;
                }
            }
            audio_mic_state_t state = mic_analyze(&detector, pcm, 256);
            if (k == 15 && test >= 3) assert(state.blow > 0.6f);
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
    puts("PASS: synthetic noise, voiced harmonics, impulse, 256 ms wind and tap ignition");
}
