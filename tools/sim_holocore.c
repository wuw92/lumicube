/*
 * Native host C simulator for LumiCube V4 HoloCore.
 * Compiles firmware/main/prism_player/holocore.c + gfx.c directly with host gcc.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "holocore.h"
#include "gfx.h"

static uint16_t s_fb[480 * 480];

static void dump_raw(const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); exit(1); }
    fwrite(s_fb, 2, 480 * 480, f);
    fclose(f);
}

int main(int argc, char **argv) {
    const char *out_dir = (argc > 1) ? argv[1] : "tools/sim_out";
    holocore_state_t st;
    holocore_init(&st);

    rtc_time_t rtc = { .valid = true, .year = 2026, .month = 4, .day = 18, .hour = 21, .minute = 42, .second = 0 };
    uint16_t amber = (uint16_t)(((255 & 0xF8u) << 8) | ((195 & 0xFCu) << 3) | (70 >> 3));

    const float dt = 0.04f; /* 25 fps */
    const int total_frames = 160; /* 6.4 seconds across 4 acts */

    char path[256];
    snprintf(path, sizeof(path), "%s/holocore_frames.bin", out_dir);
    FILE *fanim = fopen(path, "wb");
    if (!fanim) { perror(path); return 1; }

    for (int f = 0; f < total_frames; f++) {
        float t = f * dt;
        holocore_input_t in;
        memset(&in, 0, sizeof(in));
        rtc.second = (uint8_t)(f / 25);
        in.rtc = &rtc;

        if (f < 40) {
            /* Act 1: Calm Quantum Breathing (Cyan) */
            in.theme_id = 0;
            in.mic_energy = 0.08f + 0.04f * sinf(t * 2.5f);
            in.mic_bass   = 0.05f;
        } else if (f < 80) {
            /* Act 2: Left-side Voice + Clap Shockwave (Cyan) */
            in.theme_id = 0;
            float lt = (f - 40) * dt;
            in.mic_pan    = -0.78f;
            in.mic_energy = 0.55f + 0.35f * fabsf(sinf(lt * 7.0f));
            in.mic_bass   = 0.50f + 0.30f * fabsf(cosf(lt * 5.0f));
            if (f == 48 || f == 62) in.mic_pulse = 1.0f;
        } else if (f < 120) {
            /* Act 3: Desk Knock / IMU Slosh (Cyber Violet) */
            in.theme_id = 2;
            in.mic_energy = 0.22f;
            if (f >= 84 && f <= 92) {
                in.imu_ax = 1.45f;
                in.imu_ay = -0.65f;
                in.imu_az = 0.50f;
            } else if (f >= 96 && f <= 102) {
                in.imu_ax = -1.10f;
                in.imu_ay = 0.55f;
            }
            if (f == 85) holocore_trigger_ripple(&st, 0);
        } else {
            /* Act 4: Webhook Signal Beacon (Amber Gold) */
            in.theme_id = 0;
            in.mic_energy = 0.18f + 0.10f * sinf(t * 4.0f);
            in.signal_active = true;
            in.signal_color = amber;
            in.signal_label = "AGENT READY";
            if (f == 122) holocore_trigger_ripple(&st, amber);
        }

        holocore_step_and_render(&st, s_fb, dt, t, &in);

        /* Save every 2nd frame for animated GIF (12.5 fps, 80 frames) */
        if ((f & 1) == 0) {
            fwrite(s_fb, 2, 480 * 480, fanim);
        }

        /* Save 4 hero keyframes for 2x2 contact sheet */
        if (f == 24) {
            snprintf(path, sizeof(path), "%s/holo_1_calm.raw", out_dir);
            dump_raw(path);
        } else if (f == 53) {
            snprintf(path, sizeof(path), "%s/holo_2_clap.raw", out_dir);
            dump_raw(path);
        } else if (f == 91) {
            snprintf(path, sizeof(path), "%s/holo_3_imu.raw", out_dir);
            dump_raw(path);
        } else if (f == 130) {
            snprintf(path, sizeof(path), "%s/holo_4_signal.raw", out_dir);
            dump_raw(path);
        }
    }

    fclose(fanim);
    printf("Simulated %d HoloCore frames -> %s\n", total_frames, out_dir);
    return 0;
}
