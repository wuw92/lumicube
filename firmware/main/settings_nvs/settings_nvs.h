#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
#include "board_pins.h"

#define LUMI_MAX_CLIP_NAME  96
#define LUMI_MAX_SSID       33
#define LUMI_MAX_PASS       65
#define LUMI_DISABLED_BUF   512

/* These IDs are persisted in NVS and exposed by REST. Never reuse retired IDs. */
typedef enum {
    LUMI_SCENE_PLAYER    = 0,
    LUMI_SCENE_CLOCK     = 1,
    LUMI_SCENE_JELLYFISH = 5,
    LUMI_SCENE_FLAME     = 6,
} lumi_scene_t;

static inline bool lumi_scene_valid(int id) {
    return id == LUMI_SCENE_PLAYER || id == LUMI_SCENE_CLOCK ||
           id == LUMI_SCENE_JELLYFISH || id == LUMI_SCENE_FLAME;
}

typedef struct {
    prism_mode_t prism_mode;
    uint8_t brightness;          /* 16..255 */
    bool carousel_enabled;
    uint16_t carousel_interval_s;/* 10..3600 */
    bool tap_enabled;
    uint8_t tap_sensitivity;     /* 0=low, 1=med, 2=high */
    bool sleep_enabled;
    uint8_t sleep_start_hour;    /* 0..23 */
    uint8_t sleep_end_hour;      /* 0..23 */
    int8_t tz_offset_h;          /* -12..+14, default +8 */
    lumi_scene_t scene;
    uint8_t theme_id;
    bool sfx_enabled;
    char last_clip[LUMI_MAX_CLIP_NAME];
    char wifi_ssid[LUMI_MAX_SSID];
    char wifi_pass[LUMI_MAX_PASS];
    char disabled_clips[LUMI_DISABLED_BUF]; /* '\n'-delimited disabled clip names */
} lumi_settings_t;

void settings_nvs_init(void);
void settings_nvs_load(lumi_settings_t *out);
void settings_nvs_save(const lumi_settings_t *in);
void settings_nvs_save_last_clip(const char *clip_name);
void settings_nvs_save_wifi(const char *ssid, const char *pass);

bool settings_is_clip_disabled(const lumi_settings_t *s, const char *clip_name);
void settings_set_clip_disabled(lumi_settings_t *s, const char *clip_name, bool disabled);

/* REST settings */
void settings_nvs_to_json(const lumi_settings_t *s, cJSON *dst);
void settings_nvs_apply_json(lumi_settings_t *s, const cJSON *src);
