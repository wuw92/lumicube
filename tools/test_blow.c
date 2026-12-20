#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "mic_analysis.h"
#include "flame.h"

static uint16_t fb[480 * 480];
static flame_state_t flame;

typedef enum {
    ROOM, VOICE, CHATTER, SIBILANT, FAN, CLAP, PUFF, LIGHT_BREEZE, INTERRUPTED,
    NOISY_ROOM, BUFFET, OPPOSITE_PHASE, STRONG_BLOW,
} sound_t;

/* One 16 ms stereo block at 16 kHz. The first 28 blocks span 448 ms. */
static void check_sound(sound_t sound, bool extinguish) {
    mic_analysis_t detector = MIC_ANALYSIS_INIT;
    if (sound == NOISY_ROOM) detector.floor_rms = 200.0f;
    flame_init(&flame);
    unsigned seed = 42;
    float prev = 0.0f;
    for (int k = 0; k < 48; ++k) {
        int16_t pcm[512];
        for (int i = 0; i < 256; ++i) {
            seed = seed * 1664525u + 1013904223u;
            float noise = (int)(seed >> 24) - 128;
            float t = (k * 256 + i) * (6.2831853f / 16000);
            float voice = 1200 * sinf(180 * t) + 600 * sinf(540 * t) + noise * 0.5f;
            float x = noise;
            switch (sound) {
                case ROOM: break;
                case VOICE: x = voice; break;
                case CHATTER:
                    x = (0.32f + 0.2f * sinf(4 * t)) * voice + 220 * sinf(290 * t) + noise * 2.7f;
                    break;
                case SIBILANT: x = 9 * (noise - prev) + 90 * sinf(3700 * t); break;
                case FAN: x = 940 * sinf(145 * t) + 340 * sinf(290 * t) + noise; break;
                case CLAP: if (k < 3) x = noise * (120 - 40 * k); break;
                case PUFF: if (k < 9) x = noise * 6; break;
                case LIGHT_BREEZE: x = noise * 5; break;
                case INTERRUPTED: if (k % 18 < 13) x = noise * 13; break;
                case NOISY_ROOM: x = noise * 9; break;
                case BUFFET:
                case OPPOSITE_PHASE: if (k < 28) x = 950 * sinf(150 * t) + noise * 2.6f; break;
                case STRONG_BLOW: if (k < 28) x = noise * 13; break;
            }
            prev = noise;
            pcm[2 * i] = (int16_t)x;
            pcm[2 * i + 1] = (int16_t)(sound == OPPOSITE_PHASE ? -x : x);
        }
        audio_mic_state_t state = mic_analyze(&detector, pcm, 256);
        if (!extinguish || k < 23) assert(state.blow < 0.70f);
        if (k % 3 == 2) {
            flame_input_t in = { .mic_blow = state.blow, .mic_energy = state.energy };
            flame_step_and_render(&flame, fb, 0.048f, k * 0.016f, &in);
            if (sound == LIGHT_BREEZE && k == 20) assert(flame.wind_x > 0.3f);
            if (k >= 26) assert((flame.mode == FLAME_STATE_EXTINGUISHED) == extinguish);
        }
    }
    flame_input_t tap = { .tap_trigger = true };
    flame_step_and_render(&flame, fb, 0.05f, 0.8f, &tap);
    assert(flame.mode == FLAME_STATE_BURNING);
}

static void check_wisp(void) {
    rtc_time_t rtc = { .valid = false, .hour = 23 };
    flame_input_t in = { .rtc = &rtc };
    flame_init(&flame);
    flame_step_and_render(&flame, fb, 0.05f, 0, &in);
    assert(flame.mood == WISP_CALM);
    rtc.valid = true;
    flame_step_and_render(&flame, fb, 0.05f, 0.05f, &in);
    assert(flame.mood == WISP_SLEEPY);
    rtc.hour = 5;
    flame_step_and_render(&flame, fb, 0.05f, 0.10f, &in);
    assert(flame.mood == WISP_SLEEPY);
    in.mic_energy = 0.4f;
    in.mic_pan = -0.8f;
    flame_step_and_render(&flame, fb, 0.05f, 0.15f, &in);
    assert(flame.mood == WISP_CURIOUS && flame.gaze_x < 0);
    in.mic_pan = 0.8f;
    flame_step_and_render(&flame, fb, 0.05f, 0.20f, &in);
    assert(flame.gaze_x > 0);
    in.mic_blow = 0.35f;
    flame_step_and_render(&flame, fb, 0.05f, 0.25f, &in);
    assert(flame.mood == WISP_DODGING && flame.flare > 0);
    float burst = flame.flare;
    flame_step_and_render(&flame, fb, 0.05f, 0.30f, &in);
    assert(flame.flare < burst);
    rtc.hour = 6;
    in.mic_blow = in.mic_energy = 0;
    flame_step_and_render(&flame, fb, 0.05f, 0.35f, &in);
    assert(flame.mood == WISP_CALM);
    flame_extinguish(&flame);
    in.tap_trigger = true;
    flame_step_and_render(&flame, fb, 0.05f, 0.40f, &in);
    assert(flame.mood == WISP_IGNITING);
    in.tap_trigger = false;
    for (int i = 1; i < 15; ++i) flame_step_and_render(&flame, fb, 0.05f, 0.40f + i * 0.05f, &in);
    assert(flame.mood == WISP_CALM);
    puts("PASS: LumiWisp RTC boundaries, sound tracking, gust priority, spark burst, rekindling");
}

int main(void) {
    for (sound_t sound = ROOM; sound <= NOISY_ROOM; ++sound) check_sound(sound, false);
    check_sound(BUFFET, true);
    check_sound(OPPOSITE_PHASE, true);
    check_sound(STRONG_BLOW, true);
    check_wisp();
    puts("PASS: room, speech, chatter, sibilants, fan, clap, puff, breeze, gaps, elevated floor, "
         "sustained buffet, opposite phase, broadband blow, tap ignite");
}
