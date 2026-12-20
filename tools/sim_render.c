#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "gfx.h"

static uint16_t fb[PANEL_WIDTH * PANEL_HEIGHT];

static void save_ppm(const char *path, const uint16_t *buf) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        fprintf(stderr, "failed to open %s\n", path);
        exit(1);
    }
    fprintf(f, "P6\n%d %d\n255\n", PANEL_WIDTH, PANEL_HEIGHT);
    uint8_t row[PANEL_WIDTH * 3];
    for (int y = 0; y < PANEL_HEIGHT; y++) {
        for (int x = 0; x < PANEL_WIDTH; x++) {
            uint16_t p = buf[y * PANEL_WIDTH + x];
            uint8_t r = (uint8_t)(((p >> 11) & 0x1F) * 255 / 31);
            uint8_t g = (uint8_t)(((p >> 5) & 0x3F) * 255 / 63);
            uint8_t b = (uint8_t)((p & 0x1F) * 255 / 31);
            row[x * 3 + 0] = r;
            row[x * 3 + 1] = g;
            row[x * 3 + 2] = b;
        }
        fwrite(row, 1, sizeof(row), f);
    }
    fclose(f);
}

int main(int argc, char **argv) {
    const char *out_dir = (argc > 1) ? argv[1] : ".";
    char path[256];

    rtc_time_t rtc = { .valid = true, .year = 2026, .month = 12, .day = 20, .hour = 21, .minute = 42, .second = 18 };
    battery_status_t bat = { .valid = true, .percent = 86, .charging = false, .vbus_good = true };

    /* 1. Standby */
    gfx_render_standby(fb, 1.8f, true, false, "HomeWiFi", "192.168.1.42");
    snprintf(path, sizeof(path), "%s/01_standby.ppm", out_dir);
    save_ppm(path, fb);

    /* 2. Clock (Cyan) */
    gfx_render_clock(fb, 2.4f, &rtc, &bat, 0);
    snprintf(path, sizeof(path), "%s/02_clock_cyan.ppm", out_dir);
    save_ppm(path, fb);

    /* 3. Memo (Amber) */
    gfx_render_memo(fb, 1.2f, "FOCUS", "DEEP WORK", 1);
    snprintf(path, sizeof(path), "%s/03_memo_amber.ppm", out_dir);
    save_ppm(path, fb);

    /* 4. Ambient: Aurora Orbital (Violet) */
    gfx_render_ambient(fb, 3.1f, 0, 2);
    snprintf(path, sizeof(path), "%s/04_ambient_aurora.ppm", out_dir);
    save_ppm(path, fb);

    /* 5. Ambient: 3D Warp Starfield (Cyan) */
    gfx_render_ambient(fb, 4.7f, 1, 0);
    snprintf(path, sizeof(path), "%s/05_ambient_starfield.ppm", out_dir);
    save_ppm(path, fb);

    /* 6. Ambient: Hologram Vinyl (Amber) */
    gfx_render_ambient(fb, 2.2f, 2, 1);
    snprintf(path, sizeof(path), "%s/06_ambient_vinyl.ppm", out_dir);
    save_ppm(path, fb);

    /* 7. HUD Overlay on Clock */
    gfx_render_clock(fb, 2.4f, &rtc, &bat, 0);
    hud_info_t hi = {
        .bat = bat, .rtc = rtc, .prism_mode = PRISM_MODE_KEY_SIDE,
        .brightness = 224, .clip_name = "01_totoro_leaf.prism",
        .clip_index = 0, .clip_count = 2,
        .wifi_on = true, .wifi_ap_mode = false, .wifi_ssid = "HomeWiFi", .wifi_ip = "192.168.1.42",
        .sleep_enabled = true, .sleep_start = 23, .sleep_end = 7,
    };
    gfx_render_hud(fb, &hi);
    snprintf(path, sizeof(path), "%s/07_hud.ppm", out_dir);
    save_ppm(path, fb);

    /* 8. Wi-Fi Card */
    gfx_clear(fb);
    gfx_render_wifi_card(fb, true, "LumiCube-A1B2", "192.168.4.1");
    snprintf(path, sizeof(path), "%s/08_wifi_card.ppm", out_dir);
    save_ppm(path, fb);

    /* 9. Shutdown */
    gfx_render_shutdown(fb);
    snprintf(path, sizeof(path), "%s/09_shutdown.ppm", out_dir);
    save_ppm(path, fb);

    return 0;
}
