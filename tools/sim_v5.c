/*
 * Native host C simulator for LumiCube V5:
 *   1) Living Deep-Sea Jellyfish ("深海活水母")
 *   2) Sealed Floating Flame ("被封印的微火")
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "jellyfish.h"
#include "flame.h"
#include "ondevice_ui.h"
#include "gfx.h"

static uint16_t s_fb[480 * 480];

static void dump_raw(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fwrite(s_fb, 2, 480 * 480, f);
    fclose(f);
}

static void sim_jellyfish(const char *out_dir) {
    jellyfish_state_t st;
    jellyfish_init(&st);
    rtc_time_t rtc = { .valid = true, .year = 2026, .month = 12, .day = 20, .hour = 14, .minute = 30 };

    char path[256];
    snprintf(path, sizeof(path), "%s/jelly_frames.bin", out_dir);
    FILE *fanim = fopen(path, "wb");
    if (!fanim) { perror(path); exit(1); }

    const float dt = 0.04f; /* 25 fps */
    for (int f = 0; f < 160; f++) {
        float t = f * dt;
        jellyfish_input_t in;
        memset(&in, 0, sizeof(in));
        in.rtc = &rtc;

        if (f < 45) {
            /* 1. Serene Cyan-Orchid Swimming */
            in.palette_id = 0;
            in.mic_energy = 0.05f;
        } else if (f < 85) {
            /* 2. Desk Tap Startle Escape + Bioluminescent Spore Burst */
            in.palette_id = 0;
            if (f == 48) in.tap_trigger = true;
            in.mic_energy = 0.35f;
        } else if (f < 122) {
            /* 3. Golden Aurelia + Music Curiosity */
            in.palette_id = 1;
            in.mic_energy = 0.65f;
            in.mic_bass = 0.70f;
            in.mic_pan = 0.6f;
        } else {
            /* 4. Sakura Bioluminescence + Gentle Breeze */
            in.palette_id = 2;
            in.mic_blow = (f > 130 && f < 145) ? 0.35f : 0.0f;
        }

        jellyfish_step_and_render(&st, s_fb, dt, t, &in);
        if ((f & 1) == 0) fwrite(s_fb, 2, 480 * 480, fanim);

        if (f == 28) { snprintf(path, sizeof(path), "%s/jelly_1_calm.raw", out_dir); dump_raw(path); }
        if (f == 54) { snprintf(path, sizeof(path), "%s/jelly_2_startle.raw", out_dir); dump_raw(path); }
        if (f == 104){ snprintf(path, sizeof(path), "%s/jelly_3_gold.raw", out_dir); dump_raw(path); }
        if (f == 140){ snprintf(path, sizeof(path), "%s/jelly_4_sakura.raw", out_dir); dump_raw(path); }
    }
    fclose(fanim);
    printf("Simulated 160 Jellyfish frames\n");
}

static void sim_flame(const char *out_dir) {
    static flame_state_t st;
    flame_init(&st);

    char path[256];
    snprintf(path, sizeof(path), "%s/flame_frames.bin", out_dir);
    FILE *fanim = fopen(path, "wb");
    if (!fanim) { perror(path); exit(1); }

    const float dt = 0.04f;
    rtc_time_t rtc = { .valid = true, .hour = 14 };
    flame_input_t warm = { .rtc = &rtc };
    for (int w = 0; w < 35; w++) {
        flame_step_and_render(&st, s_fb, dt, w * dt, &warm);
    }

    for (int f = 0; f < 300; f++) {
        float t = (35 + f) * dt;
        flame_input_t in = { .rtc = &rtc };
        if (f < 55) {
            /* 1. Amber 3D Helical Fire Vortex */
            in.chem_id = 0;
            in.mic_energy = 0.08f;
        } else if (f < 105) {
            /* 2. Wind-Bent Draft + Spark Shear -> Blow-out at f=96 */
            in.chem_id = 0;
            in.mic_pan = 0.85f;
            in.mic_blow = (f < 96) ? 0.48f : 0.86f;
        } else if (f < 158) {
            /* 3. Blown-Out 3D Spiraling Smoke + Fresnel Ember Orb */
            in.chem_id = 0;
        } else if (f < 200) {
            /* 6. Converging 3D Golden Spark Re-Ignition */
            in.chem_id = 0;
            if (f == 158) in.tap_trigger = true;
        } else if (f < 250) {
            /* 4. Spirit Cyan 3D Vortex */
            in.chem_id = 1;
            in.mic_energy = 0.25f;
        } else {
            /* 5. Amethyst 3D Vortex */
            in.chem_id = 2;
            in.mic_energy = 0.22f;
        }

        flame_step_and_render(&st, s_fb, dt, t, &in);
        if ((f & 1) == 0) fwrite(s_fb, 2, 480 * 480, fanim);

        if (f == 24)  { snprintf(path, sizeof(path), "%s/flame_1_amber.raw", out_dir);    dump_raw(path); }
        if (f == 78)  { snprintf(path, sizeof(path), "%s/flame_2_draft.raw", out_dir);    dump_raw(path); }
        if (f == 138) { snprintf(path, sizeof(path), "%s/flame_3_smoke.raw", out_dir);    dump_raw(path); }
        if (f == 228) { snprintf(path, sizeof(path), "%s/flame_4_cyan.raw", out_dir);     dump_raw(path); }
        if (f == 278) { snprintf(path, sizeof(path), "%s/flame_5_amethyst.raw", out_dir); dump_raw(path); }
        if (f == 163) { snprintf(path, sizeof(path), "%s/flame_6_ignite.raw", out_dir);   dump_raw(path); }
    }
    fclose(fanim);
    printf("Simulated 300 3D Vortex Flame frames\n");
}

static void sim_ui(const char *out_dir) {
    char path[256];
    static jellyfish_state_t jst; jellyfish_init(&jst);
    static flame_state_t fst; flame_init(&fst);
    rtc_time_t rtc = { .valid = true, .year = 2026, .month = 12, .day = 20, .hour = 21, .minute = 42, .second = 18 };
    battery_status_t bat = { .valid = true, .percent = 86, .charging = false };
    lumi_settings_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.prism_mode = PRISM_MODE_KEY_SIDE;
    cfg.brightness = 224;
    cfg.sfx_enabled = true;
    cfg.tap_enabled = true;
    cfg.scene = LUMI_SCENE_CLOCK;

    /* Warm up jellyfish & flame */
    jellyfish_input_t jin = { .rtc = &rtc };
    flame_input_t fin = { 0 };
    for (int i = 0; i < 35; i++) {
        jellyfish_step_and_render(&jst, s_fb, 0.04f, i * 0.04f, &jin);
        flame_step_and_render(&fst, s_fb, 0.04f, i * 0.04f, &fin);
    }

    /* 1. Wrap from the clock to Jellyfish */
    jellyfish_step_and_render(&jst, s_fb, 0.04f, 1.5f, &jin);
    ondevice_ui_t ui = {0};
    ondevice_ui_handle(&ui, &cfg, BTN_EV_KEY3_SHORT, 0);
    ondevice_ui_render(s_fb, &ui, &cfg, "OFF", 50000);
    snprintf(path, sizeof(path), "%s/ui_1_jelly.raw", out_dir);
    dump_raw(path);

    /* 2. Advance again while the title is visible */
    flame_step_and_render(&fst, s_fb, 0.04f, 1.5f, &fin);
    ondevice_ui_handle(&ui, &cfg, BTN_EV_KEY3_SHORT, 120000);
    ondevice_ui_render(s_fb, &ui, &cfg, "OFF", 170000);
    snprintf(path, sizeof(path), "%s/ui_2_flame.raw", out_dir);
    dump_raw(path);

    /* 3. Zero-Web Quick Settings overlay */
    jellyfish_step_and_render(&jst, s_fb, 0.04f, 1.6f, &jin);
    ondevice_ui_handle(&ui, &cfg, BTN_EV_KEY3_LONG, 1000000);
    ondevice_ui_handle(&ui, &cfg, BTN_EV_KEY3_SHORT, 1200000);
    ondevice_ui_render(s_fb, &ui, &cfg, "OFF", 1300000);
    snprintf(path, sizeof(path), "%s/ui_3_settings.raw", out_dir);
    dump_raw(path);

    /* 4. Upgraded Smooth Vector Clock */
    gfx_render_clock(s_fb, 1.5f, &rtc, &bat, 0);
    snprintf(path, sizeof(path), "%s/ui_4_clock.raw", out_dir);
    dump_raw(path);
    printf("Simulated 4 On-Device UI & Clock frames\n");
}

int main(int argc, char **argv) {
    const char *out_dir = (argc > 1) ? argv[1] : "tools/sim_out";
    sim_jellyfish(out_dir);
    sim_flame(out_dir);
    sim_ui(out_dir);
    return 0;
}
