#include "ondevice_ui.h"
#include "gfx.h"
#include <stdio.h>

enum { BRIGHTNESS, OPTICS, SOUND, TAP, WIFI, ROW_COUNT };
static const struct {
    lumi_scene_t scene;
    const char *name;
} exhibits[] = {
    { LUMI_SCENE_JELLYFISH, "JELLYFISH" },
    { LUMI_SCENE_FLAME,     "SEALED FLAME" },
    { LUMI_SCENE_PLAYER,    "PRISM CLIPS" },
    { LUMI_SCENE_CLOCK,     "HOLO CLOCK" },
};
enum { EXHIBIT_COUNT = sizeof(exhibits) / sizeof(exhibits[0]) };

static int exhibit_index(lumi_scene_t scene) {
    for (int i = 0; i < EXHIBIT_COUNT; ++i) {
        if (exhibits[i].scene == scene) return i;
    }
    return 0;
}

ondevice_ui_action_t ondevice_ui_handle(ondevice_ui_t *ui, lumi_settings_t *cfg,
                                       button_event_t event, int64_t now_us) {
    if (event == BTN_EV_NONE && (!ui->settings_open || now_us < ui->expire_us)) {
        return UI_ACT_NONE;
    }
    if (ui->settings_open) {
        ui->expire_us = now_us + 8000000;
        if (event == BTN_EV_KEY3_SHORT) {
            ui->row = (ui->row + 1) % ROW_COUNT;
            return UI_ACT_MOVE;
        }
        if (event == BTN_EV_BOOT_LONG) return UI_ACT_WIFI;
        if (event == BTN_EV_BOOT_SHORT) {
            switch (ui->row) {
                case BRIGHTNESS: {
                    uint8_t b = cfg->brightness;
                    cfg->brightness = b < 80 ? 112 : b < 150 ? 176 : b < 210 ? 245 : 48;
                    break;
                }
                case OPTICS: cfg->prism_mode = (cfg->prism_mode + 1) % PRISM_MODE_COUNT; break;
                case SOUND: cfg->sfx_enabled = !cfg->sfx_enabled; break;
                case TAP: cfg->tap_enabled = !cfg->tap_enabled; break;
                case WIFI: return UI_ACT_WIFI;
            }
            return UI_ACT_APPLY;
        }
        *ui = (ondevice_ui_t){0};
        return UI_ACT_CLOSE;
    }

    /* The title is feedback only: it never changes the next press's meaning. */
    ui->expire_us = 0;
    switch (event) {
        case BTN_EV_KEY3_SHORT:
            cfg->scene = exhibits[(exhibit_index(cfg->scene) + 1) % EXHIBIT_COUNT].scene;
            ui->expire_us = now_us + 2000000;
            return UI_ACT_SCENE;
        case BTN_EV_KEY3_LONG:
            ui->settings_open = true;
            ui->expire_us = now_us + 8000000;
            return UI_ACT_OPEN;
        case BTN_EV_BOOT_SHORT: return UI_ACT_PRIMARY;
        case BTN_EV_BOOT_LONG: return UI_ACT_WIFI;
        case BTN_EV_PWR_SHORT: return UI_ACT_GLANCE;
        default: return UI_ACT_NONE;
    }
}

void ondevice_ui_render(uint16_t *fb, const ondevice_ui_t *ui, const lumi_settings_t *cfg,
                        const char *wifi_value, int64_t now_us) {
    uint16_t accent = gfx_rgb565(90, 235, 255);
    uint16_t white = gfx_rgb565(240, 248, 255);
    uint16_t dim = gfx_rgb565(155, 185, 210);
    if (!ui->settings_open) {
        int64_t left = ui->expire_us - now_us;
        if (left <= 0) return;
        int alpha = left >= 400000 ? 255 : (int)(255 * left / 400000);
        int active = exhibit_index(cfg->scene);
        gfx_fill_round_rect_aa(fb, 60, 374, 360, 74, 12, 0, alpha * 2 / 3);
        gfx_draw_text_smooth_centered(fb, 240, 385, exhibits[active].name, 22, 1.8f, white, alpha);
        for (int i = 0; i < EXHIBIT_COUNT; ++i) {
            float x = 240 + (i - 0.5f * (EXHIBIT_COUNT - 1)) * 22;
            gfx_fill_circle_aa(fb, x, 428, i == active ? 4.5f : 2.2f,
                               i == active ? accent : dim, i == active ? alpha : alpha * 2 / 3);
        }
        return;
    }

    gfx_fill_round_rect_aa(fb, 36, 72, 408, 342, 22, 0, 230);
    gfx_draw_text_smooth_centered(fb, 240, 92, "QUICK SETTINGS", 18, 1.6f, accent, 245);
    gfx_draw_line_aa(fb, 72, 126, 408, 126, 0.7f, accent, 135);
    char brightness[8];
    snprintf(brightness, sizeof(brightness), "%u%%", (unsigned)cfg->brightness * 100 / 255);
    static const char *labels[ROW_COUNT] = { "BRIGHTNESS", "OPTICS", "SOUND FX", "TAP REACT", "WI-FI WEB" };
    const char *values[ROW_COUNT] = {
        brightness,
        cfg->prism_mode == PRISM_MODE_KEY_SIDE ? "PRISM-KEY" :
        cfg->prism_mode == PRISM_MODE_USB_SIDE ? "PRISM-USB" : "DIRECT",
        cfg->sfx_enabled ? "ON" : "MUTE", cfg->tap_enabled ? "ON" : "OFF", wifi_value,
    };
    for (int i = 0; i < ROW_COUNT; ++i) {
        float y = 146 + 43 * i;
        bool selected = i == ui->row;
        if (selected) {
            gfx_fill_circle_aa(fb, 66, y + 8, 4, accent, 255);
            gfx_draw_line_aa(fb, 82, y + 27, 407, y + 27, 0.8f, accent, 160);
        }
        float stroke = selected ? 1.6f : 1.2f;
        gfx_draw_text_smooth(fb, 82, y, labels[i], 16, stroke, selected ? white : dim, 245);
        gfx_draw_text_smooth(fb, 407 - gfx_text_width_smooth(values[i], 16), y,
                             values[i], 16, stroke, selected ? accent : dim, 245);
    }
    gfx_draw_text_smooth_centered(fb, 240, 365, "KEY3 NEXT * BOOT SET", 13, 1.1f, white, 225);
    gfx_draw_text_smooth_centered(fb, 240, 388, "PWR EXIT", 12, 1.0f, dim, 210);
}
