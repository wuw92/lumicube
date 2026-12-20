/*
 * LumiCube V5 — Two-Button Zero-Web On-Device UI
 *
 * Design rule: "KEY3 selects, BOOT confirms; screen always shows the next step."
 * Pure-black transparent aesthetic (hairlines + anti-aliased smooth vector text,
 * NO opaque boxes or blocky 8x8 pixel text inside the 40mm NPBS prism!).
 */
#include "ondevice_ui.h"
#include "gfx.h"
#include <stdio.h>
#include <string.h>

#define UI_IDLE_TIMEOUT_US  8000000LL  /* 8.0 s auto-dismiss */

typedef struct {
    lumi_scene_t scene;
    const char *name;
    const char *sub;
} exhibit_entry_t;

static const exhibit_entry_t s_exhibits[LUMI_SCENE_COUNT] = {
    { LUMI_SCENE_JELLYFISH, "JELLYFISH",    "TAP TO STARTLE"       },
    { LUMI_SCENE_FLAME,     "SEALED FLAME", "BLOW TO EXTINGUISH"   },
    { LUMI_SCENE_PLAYER,    "PRISM CLIPS",  "KEY3 NEXT CLIP"       },
    { LUMI_SCENE_CLOCK,     "HOLO CLOCK",   "KEY3 THEME"           },
    { LUMI_SCENE_HOLOCORE,  "HOLOCORE",     "SOUND + TAP REACT"    },
    { LUMI_SCENE_AMBIENT,   "AMBIENT FX",   "KEY3 NEXT STYLE"      },
    { LUMI_SCENE_MEMO,      "NEON MEMO",    "KEY3 THEME"           },
};

static int find_exhibit_idx(lumi_scene_t sc) {
    for (int i = 0; i < LUMI_SCENE_COUNT; i++) {
        if (s_exhibits[i].scene == sc) return i;
    }
    return 0;
}

static uint8_t next_bri_step(uint8_t b) {
    if (b < 80)  return 112; /* 44% */
    if (b < 150) return 176; /* 69% */
    if (b < 210) return 245; /* 96% */
    return 48;               /* 19% night */
}

void ondevice_ui_init(ondevice_ui_t *ui) {
    if (!ui) return;
    memset(ui, 0, sizeof(*ui));
}

bool ondevice_ui_is_open(const ondevice_ui_t *ui) {
    return ui && ui->mode != UI_MODE_NONE;
}

void ondevice_ui_open_picker(ondevice_ui_t *ui, lumi_scene_t current, int64_t now_us) {
    if (!ui) return;
    ui->mode = UI_MODE_PICKER;
    ui->saved_scene = current;
    ui->picker_idx = find_exhibit_idx(current);
    ui->expire_us = now_us + UI_IDLE_TIMEOUT_US;
}

void ondevice_ui_open_settings(ondevice_ui_t *ui, int64_t now_us) {
    if (!ui) return;
    ui->mode = UI_MODE_SETTINGS;
    ui->setting_row = 0;
    ui->expire_us = now_us + UI_IDLE_TIMEOUT_US;
}

void ondevice_ui_close(ondevice_ui_t *ui, lumi_settings_t *cfg, bool revert_picker) {
    if (!ui) return;
    if (revert_picker && ui->mode == UI_MODE_PICKER && cfg) {
        cfg->scene = ui->saved_scene;
    }
    ui->mode = UI_MODE_NONE;
}

ondevice_ui_action_t ondevice_ui_on_key3_short(ondevice_ui_t *ui, lumi_settings_t *cfg, int64_t now_us) {
    if (!ui || !cfg) return UI_ACT_NONE;
    ui->expire_us = now_us + UI_IDLE_TIMEOUT_US;

    if (ui->mode == UI_MODE_PICKER) {
        ui->picker_idx = (ui->picker_idx + 1) % LUMI_SCENE_COUNT;
        cfg->scene = s_exhibits[ui->picker_idx].scene;
        return UI_ACT_PREVIEW_CHANGED;
    }
    if (ui->mode == UI_MODE_SETTINGS) {
        ui->setting_row = (ui->setting_row + 1) % 5;
        return UI_ACT_NONE;
    }
    return UI_ACT_NONE;
}

ondevice_ui_action_t ondevice_ui_on_boot_short(ondevice_ui_t *ui, lumi_settings_t *cfg, int64_t now_us) {
    if (!ui || !cfg) return UI_ACT_NONE;
    ui->expire_us = now_us + UI_IDLE_TIMEOUT_US;

    if (ui->mode == UI_MODE_PICKER) {
        cfg->scene = s_exhibits[ui->picker_idx].scene;
        ui->saved_scene = cfg->scene;
        ui->mode = UI_MODE_NONE;
        return UI_ACT_CONFIRMED;
    }
    if (ui->mode == UI_MODE_SETTINGS) {
        switch (ui->setting_row) {
            case 0: /* BRIGHTNESS */
                cfg->brightness = next_bri_step(cfg->brightness);
                return UI_ACT_CONFIRMED;
            case 1: /* OPTICS */
                cfg->prism_mode = (prism_mode_t)((cfg->prism_mode + 1) % PRISM_MODE_COUNT);
                return UI_ACT_CONFIRMED;
            case 2: /* SOUND FX */
                cfg->sfx_enabled = !cfg->sfx_enabled;
                return UI_ACT_CONFIRMED;
            case 3: /* TAP REACT */
                cfg->tap_enabled = !cfg->tap_enabled;
                return UI_ACT_CONFIRMED;
            case 4: /* WI-FI WEB */
                ui->mode = UI_MODE_NONE;
                return UI_ACT_TOGGLE_WIFI;
            default:
                break;
        }
    }
    return UI_ACT_NONE;
}

ondevice_ui_action_t ondevice_ui_tick(ondevice_ui_t *ui, lumi_settings_t *cfg, int64_t now_us) {
    if (!ui || ui->mode == UI_MODE_NONE) return UI_ACT_NONE;
    if (now_us >= ui->expire_us) {
        if (ui->mode == UI_MODE_PICKER && cfg) {
            /* Timeout keeps current preview cleanly if user stopped on it */
            ui->mode = UI_MODE_NONE;
            return UI_ACT_CONFIRMED;
        }
        ui->mode = UI_MODE_NONE;
    }
    return UI_ACT_NONE;
}

void ondevice_ui_render(uint16_t *fb, const ondevice_ui_t *ui,
                        const lumi_settings_t *cfg, bool wifi_active) {
    if (!fb || !ui || !cfg || ui->mode == UI_MODE_NONE) return;

    uint16_t accent = gfx_rgb565(90, 235, 255);
    uint16_t white  = gfx_rgb565(240, 248, 255);
    uint16_t dim    = gfx_rgb565(120, 155, 185);

    if (ui->mode == UI_MODE_PICKER) {
        /* Subtle dark vignette only at very bottom for effortless legibility over live exhibit */
        gfx_fill_round_rect_aa(fb, 34, 348, 412, 108, 18, gfx_rgb565(0, 0, 0), 175);
        gfx_draw_line_aa(fb, 76, 352, 404, 352, 0.9f, accent, 140);

        /* Pagination dots */
        int n = LUMI_SCENE_COUNT;
        float spacing = 22.0f;
        float start_x = 240.0f - 0.5f * (float)(n - 1) * spacing;
        for (int i = 0; i < n; i++) {
            float dx = start_x + (float)i * spacing;
            if (i == ui->picker_idx) {
                gfx_fill_circle_aa(fb, dx, 368.0f, 4.4f, accent, 240);
            } else {
                gfx_fill_circle_aa(fb, dx, 368.0f, 2.2f, dim, 130);
            }
        }

        const exhibit_entry_t *ex = &s_exhibits[ui->picker_idx];
        gfx_draw_text_smooth_centered(fb, 240.0f, 384.0f, ex->name, 26.0f, 2.3f, white, 245);
        gfx_draw_text_smooth_centered(fb, 240.0f, 420.0f, ex->sub,  13.0f, 1.3f, accent, 185);
        gfx_draw_text_smooth_centered(fb, 240.0f, 440.0f, "KEY3 NEXT * BOOT OK", 11.0f, 1.15f, dim, 165);
        return;
    }

    if (ui->mode == UI_MODE_SETTINGS) {
        /* Clean floating dark scrim so settings read crisply inside crystal glass */
        gfx_fill_round_rect_aa(fb, 36, 76, 408, 328, 22, gfx_rgb565(0, 0, 0), 215);
        gfx_draw_line_aa(fb, 86, 122, 394, 122, 1.0f, accent, 135);
        gfx_draw_text_smooth_centered(fb, 240.0f, 92.0f, "QUICK SETTINGS", 18.0f, 1.8f, accent, 235);

        char bri_val[16];
        snprintf(bri_val, sizeof(bri_val), "%u%%", (unsigned)(cfg->brightness * 100 / 255));
        const char *opt_val = (cfg->prism_mode == PRISM_MODE_KEY_SIDE) ? "PRISM-KEY"
                            : (cfg->prism_mode == PRISM_MODE_USB_SIDE) ? "PRISM-USB" : "DIRECT";

        const char *labels[5] = { "BRIGHTNESS", "OPTICS", "SOUND FX", "TAP REACT", "WI-FI WEB" };
        const char *vals[5]   = {
            bri_val,
            opt_val,
            cfg->sfx_enabled ? "ON" : "MUTE",
            cfg->tap_enabled ? "ON" : "OFF",
            wifi_active ? "ACTIVE" : "OFF",
        };

        for (int i = 0; i < 5; i++) {
            float ry = 144.0f + (float)i * 44.0f;
            bool sel = (i == ui->setting_row);
            if (sel) {
                gfx_draw_line_aa(fb, 62.0f, ry + 26.0f, 418.0f, ry + 26.0f, 0.9f, accent, 150);
                gfx_fill_circle_aa(fb, 68.0f, ry + 9.0f, 4.0f, accent, 245);
            }
            uint16_t lc = sel ? white : dim;
            uint16_t vc = sel ? accent : white;
            uint8_t  la = sel ? 245 : 165;
            uint8_t  va = sel ? 245 : 155;
            gfx_draw_text_smooth(fb, 84.0f, ry, labels[i], 16.0f, sel ? 1.7f : 1.3f, lc, la);
            float vw = gfx_text_width_smooth(vals[i], 16.0f);
            gfx_draw_text_smooth(fb, 410.0f - vw, ry, vals[i], 16.0f, sel ? 1.8f : 1.4f, vc, va);
        }

        gfx_draw_line_aa(fb, 86, 366, 394, 366, 0.8f, dim, 95);
        gfx_draw_text_smooth_centered(fb, 240.0f, 378.0f, "KEY3 MOVE * BOOT SET", 12.0f, 1.2f, dim, 185);
    }
}
