#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "cJSON.h"
#include "board_pins.h"

#define LUMI_MAX_CLIP_NAME  96
#define LUMI_MAX_SSID       33
#define LUMI_MAX_PASS       65
#define LUMI_DISABLED_BUF   512
#define LUMI_MAX_MEMO_TITLE 40
#define LUMI_MAX_MEMO_SUB   48

typedef enum {
    LUMI_SCENE_PLAYER    = 0,  /* .prism clip playback */
    LUMI_SCENE_CLOCK     = 1,  /* V2: Holographic floating clock */
    LUMI_SCENE_MEMO      = 2,  /* V2: Holographic neon message board */
    LUMI_SCENE_AMBIENT   = 3,  /* V3: Real-time procedural holographic ambient */
    LUMI_SCENE_HOLOCORE  = 4,  /* V4: Interactive acoustic+inertial HoloCore */
    LUMI_SCENE_JELLYFISH = 5,  /* V5: Living Deep-Sea Jellyfish (default) */
    LUMI_SCENE_FLAME     = 6,  /* V5: Blow-reactive Sealed Floating Flame */
    LUMI_SCENE_COUNT     = 7,
} lumi_scene_t;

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
    lumi_scene_t scene;          /* V2/V3: active display scene */
    uint8_t theme_id;            /* V2/V3: 0=Cyan, 1=Amber, 2=Violet, 3=White */
    uint8_t ambient_style;       /* V3: 0=Aurora, 1=Starfield, 2=Vinyl */
    bool sfx_enabled;            /* V3: ES8311 micro-SFX toggle */
    char memo_title[LUMI_MAX_MEMO_TITLE];
    char memo_sub[LUMI_MAX_MEMO_SUB];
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

/* Single source of truth for REST API & WebSerial JSON serialization */
void settings_nvs_to_json(const lumi_settings_t *s, cJSON *dst);
void settings_nvs_apply_json(lumi_settings_t *s, const cJSON *src);
