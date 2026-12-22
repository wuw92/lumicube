#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "mic_analysis.h"
#include "flame.h"

static uint16_t fb[480 * 480];
static flame_state_t flame;

typedef enum {
    ROOM, VOICE, CHATTER, SIBILANT, FAN, CLAP, PUFF, LIGHT_BREEZE, INTERRUPTED,
    NOISY_ROOM, MEDIUM_BLOW, FLUTTER, BUFFET, OPPOSITE_PHASE, STRONG_BLOW,
} sound_t;

/* One 16 ms stereo block at 16 kHz; the renderer samples every third block. */
static void check_sound(sound_t sound, int earliest_ms, int latest_ms) {
    mic_analysis_t detector = MIC_ANALYSIS_INIT;
    if (sound == NOISY_ROOM) detector.floor_rms = 260.0f;
    flame_init(&flame);
    unsigned seed = 42;
    float prev = 0.0f, port = 0.0f, wind = 0.0f;
    int trigger_ms = 0;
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
                case SIBILANT: if (k < 8) x = 9 * (noise - prev) + 90 * sinf(3700 * t); break;
                case FAN: x = 940 * sinf(145 * t) + 340 * sinf(290 * t) + noise; break;
                case CLAP: if (k < 3) x = noise * (120 - 40 * k); break;
                case PUFF: if (k < 6) x = noise * 4; break;
                case LIGHT_BREEZE: x = noise * 2.7f; break;
                case INTERRUPTED: if (k % 18 < 6) x = noise * 13; break;
                case NOISY_ROOM: x = noise * 9; break;
                case MEDIUM_BLOW: if (k < 18) x = 3 * (noise - prev); break;
                case FLUTTER: if (k < 21 && (k < 8 || k >= 10)) x = noise * 4; break;
                case BUFFET:
                case OPPOSITE_PHASE:
                    /* Irregular low-band pressure, not a periodic motor tone. */
                    port += 0.10f * (noise - port);
                    wind += 0.30f * (port - wind);
                    if (k < 18) x = 70 * wind;
                    break;
                case STRONG_BLOW: if (k < 12) x = noise * 13; break;
            }
            prev = noise;
            pcm[2 * i] = (int16_t)x;
            pcm[2 * i + 1] = (int16_t)(sound == OPPOSITE_PHASE ? -x : x);
        }
        audio_mic_state_t state = mic_analyze(&detector, pcm, 256);
        if (!trigger_ms && state.blow >= 0.70f) trigger_ms = (k + 1) * 16;
        if (k % 3 == 2) {
            flame_input_t in = { .mic_blow = state.blow, .mic_energy = state.energy };
            flame_step_and_render(&flame, fb, 0.048f, k * 0.016f, &in);
            if ((sound == LIGHT_BREEZE || sound == PUFF) && k == 5)
                assert(flame.mood == WISP_DODGING && flame.wind_x > 0.3f);
            assert((flame.mode == FLAME_STATE_EXTINGUISHED) == (trigger_ms != 0));
        }
    }
    if (trigger_ms < earliest_ms || trigger_ms > latest_ms)
        fprintf(stderr, "Sound %d: triggered at %d ms, expected %d..%d ms\n",
                sound, trigger_ms, earliest_ms, latest_ms);
    assert(trigger_ms >= earliest_ms && trigger_ms <= latest_ms);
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
    for (sound_t sound = ROOM; sound <= NOISY_ROOM; ++sound) check_sound(sound, 0, 0);
    check_sound(MEDIUM_BLOW, 240, 272);
    check_sound(FLUTTER, 288, 336);
    check_sound(BUFFET, 176, 288);
    check_sound(OPPOSITE_PHASE, 176, 288);
    check_sound(STRONG_BLOW, 176, 192);
    check_wisp();
    puts("PASS: room, speech, chatter, sibilants, fan, clap, puff, breeze, gaps, elevated floor, "
         "medium breath, 32 ms flutter, low-band buffet, opposite phase, strong blow, tap ignite");
}
