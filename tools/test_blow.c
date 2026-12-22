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
                assert(flame.wind_x > 0.3f && flame.vortex_spin > 1.05f);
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

static void assert_pure_black_corners(void) {
    assert(fb[0] == 0);
    assert(fb[479] == 0);
    assert(fb[479 * 480] == 0);
    assert(fb[480 * 480 - 1] == 0);
}

static int count_lit_pixels(int x0, int y0, int x1, int y1) {
    int n = 0;
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x)
            if (fb[y * 480 + x] != 0) ++n;
    return n;
}

static void check_vortex_3d(void) {
    rtc_time_t rtc = { .valid = true, .hour = 14 };
    flame_input_t in = { .rtc = &rtc, .chem_id = 0 };
    flame_init(&flame);

    /* 1. Steady burning 3D vortex across all 3 chemistries */
    for (uint8_t c = 0; c < 3; ++c) {
        in.chem_id = c;
        for (int i = 0; i < 8; ++i)
            flame_step_and_render(&flame, fb, 0.04f, (c * 8 + i) * 0.04f, &in);
        assert(flame.mode == FLAME_STATE_BURNING);
        assert_pure_black_corners();
        assert(count_lit_pixels(120, 80, 360, 400) > 6000);
    }

    /* 2. Wind-sheared draft bends 3D vortex, accelerates spin, and boosts flare */
    in.chem_id = 0;
    in.mic_blow = 0.45f;
    in.mic_pan = 0.8f;
    for (int i = 0; i < 10; ++i)
        flame_step_and_render(&flame, fb, 0.04f, 1.0f + i * 0.04f, &in);
    assert(flame.mode == FLAME_STATE_BURNING);
    assert(flame.wind_x > 0.9f);
    assert(flame.vortex_spin > 1.4f);
    assert(flame.flare > 0.3f);
    assert_pure_black_corners();

    /* 3. Blow-out collapses into 3D spiraling smoke + pulsing Fresnel ember orb */
    in.mic_blow = 0.85f;
    flame_step_and_render(&flame, fb, 0.04f, 1.5f, &in);
    assert(flame.mode == FLAME_STATE_EXTINGUISHED);
    float e0 = flame.ember_glow;
    in.mic_blow = 0.0f;
    for (int i = 0; i < 25; ++i)
        flame_step_and_render(&flame, fb, 0.04f, 1.54f + i * 0.04f, &in);
    assert(flame.mode == FLAME_STATE_EXTINGUISHED);
    assert(flame.ember_glow < e0);
    assert(flame.smoke_rise > 0.5f);
    assert(count_lit_pixels(210, 330, 270, 385) > 200); /* 3D ember orb */
    assert(count_lit_pixels(150, 90, 330, 320) > 800);  /* 3D spiraling smoke */
    assert_pure_black_corners();

    /* 4. Tap rekindling triggers converging 3D sparks + bloom, then settles */
    in.tap_trigger = true;
    flame_step_and_render(&flame, fb, 0.04f, 2.60f, &in);
    assert(flame.mode == FLAME_STATE_BURNING);
    assert(flame.ignite_flash > 0.8f);
    in.tap_trigger = false;
    for (int i = 0; i < 24; ++i)
        flame_step_and_render(&flame, fb, 0.04f, 2.64f + i * 0.04f, &in);
    assert(flame.mode == FLAME_STATE_BURNING);
    assert(flame.ignite_flash == 0.0f);
    assert_pure_black_corners();

    /* 5. Late-night RTC calm smoothly eases vortex spin without breaking flame */
    rtc.hour = 23;
    for (int i = 0; i < 30; ++i)
        flame_step_and_render(&flame, fb, 0.04f, 3.60f + i * 0.04f, &in);
    assert(flame.night_calm > 0.7f);
    assert(flame.vortex_spin < 0.95f);
    puts("PASS: 3D vortex chemistries, wind shear, 3D smoke + ember, converging tap re-ignite, RTC calm");
}

int main(void) {
    for (sound_t sound = ROOM; sound <= NOISY_ROOM; ++sound) check_sound(sound, 0, 0);
    check_sound(MEDIUM_BLOW, 240, 272);
    check_sound(FLUTTER, 288, 336);
    check_sound(BUFFET, 176, 288);
    check_sound(OPPOSITE_PHASE, 176, 288);
    check_sound(STRONG_BLOW, 176, 192);
    check_vortex_3d();
    puts("PASS: room, speech, chatter, sibilants, fan, clap, puff, breeze, gaps, elevated floor, "
         "medium breath, 32 ms flutter, low-band buffet, opposite phase, strong blow, tap ignite");
}
