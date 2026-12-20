#pragma once

#include "buttons.h"
#include "settings_nvs.h"

typedef struct {
    bool settings_open;
    int row;
    int64_t expire_us;
} ondevice_ui_t;

typedef enum {
    UI_ACT_NONE,
    UI_ACT_SCENE,
    UI_ACT_PRIMARY,
    UI_ACT_OPEN,
    UI_ACT_MOVE,
    UI_ACT_APPLY,
    UI_ACT_CLOSE,
    UI_ACT_WIFI,
    UI_ACT_GLANCE,
} ondevice_ui_action_t;

ondevice_ui_action_t ondevice_ui_handle(ondevice_ui_t *ui, lumi_settings_t *cfg,
                                       button_event_t event, int64_t now_us);
void ondevice_ui_render(uint16_t *fb, const ondevice_ui_t *ui, const lumi_settings_t *cfg,
                        const char *wifi_value, int64_t now_us);
