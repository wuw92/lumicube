#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "settings_nvs.h"

typedef enum {
    UI_MODE_NONE = 0,
    UI_MODE_PICKER,    /* Double-click KEY3: live full-screen exhibit switcher */
    UI_MODE_SETTINGS,  /* Long-press KEY3: zero-web 5-item quick settings */
} ondevice_ui_mode_t;

typedef struct {
    ondevice_ui_mode_t mode;
    int picker_idx;         /* index into ordered exhibit list */
    lumi_scene_t saved_scene;
    int setting_row;        /* 0..4 */
    int64_t expire_us;
} ondevice_ui_t;

typedef enum {
    UI_ACT_NONE = 0,
    UI_ACT_PREVIEW_CHANGED, /* preview scene changed (fade + render) */
    UI_ACT_CONFIRMED,       /* settings/scene confirmed -> save NVS */
    UI_ACT_TOGGLE_WIFI,     /* user toggled Wi-Fi inside quick settings */
} ondevice_ui_action_t;

void ondevice_ui_init(ondevice_ui_t *ui);
bool ondevice_ui_is_open(const ondevice_ui_t *ui);
void ondevice_ui_open_picker(ondevice_ui_t *ui, lumi_scene_t current, int64_t now_us);
void ondevice_ui_open_settings(ondevice_ui_t *ui, int64_t now_us);
void ondevice_ui_close(ondevice_ui_t *ui, lumi_settings_t *cfg, bool revert_picker);

/* Handle KEY3_SHORT (next/move), BOOT_SHORT (confirm/toggle), KEY3_LONG (close) */
ondevice_ui_action_t ondevice_ui_on_key3_short(ondevice_ui_t *ui, lumi_settings_t *cfg, int64_t now_us);
ondevice_ui_action_t ondevice_ui_on_boot_short(ondevice_ui_t *ui, lumi_settings_t *cfg, int64_t now_us);
ondevice_ui_action_t ondevice_ui_tick(ondevice_ui_t *ui, lumi_settings_t *cfg, int64_t now_us);

/* Render pure-black-friendly minimalist vector overlay */
void ondevice_ui_render(uint16_t *fb, const ondevice_ui_t *ui,
                        const lumi_settings_t *cfg, bool wifi_active);
