#include "settings_nvs.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "settings_nvs";
static const char *NS  = "lumicube";

static void set_defaults(lumi_settings_t *s) {
    memset(s, 0, sizeof(*s));
    s->prism_mode          = PRISM_MODE_KEY_SIDE;
    s->brightness          = 224;
    s->carousel_enabled    = true;
    s->carousel_interval_s = 60;
    s->tap_enabled         = true;
    s->tap_sensitivity     = 1;
    s->sleep_enabled       = false;
    s->sleep_start_hour    = 23;
    s->sleep_end_hour      = 7;
    s->tz_offset_h         = 8;
    s->scene               = LUMI_SCENE_JELLYFISH;
    s->theme_id            = 0;
    s->ambient_style       = 0;
    s->sfx_enabled         = true;
    strncpy(s->memo_title, "FOCUS", sizeof(s->memo_title) - 1);
    strncpy(s->memo_sub, "LUMICUBE", sizeof(s->memo_sub) - 1);
}

void settings_nvs_init(void) {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
}

static void read_str(nvs_handle_t h, const char *key, char *dst, size_t max_len) {
    size_t len = max_len;
    if (nvs_get_str(h, key, dst, &len) != ESP_OK) {
        dst[0] = '\0';
    }
}

void settings_nvs_load(lumi_settings_t *out) {
    set_defaults(out);
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READONLY, &h) != ESP_OK) {
        ESP_LOGI(TAG, "using default settings");
        return;
    }

    uint8_t u8 = 0;
    uint16_t u16 = 0;
    int8_t i8 = 0;

    if (nvs_get_u8(h, "prism_mode", &u8) == ESP_OK && u8 < PRISM_MODE_COUNT) {
        out->prism_mode = (prism_mode_t)u8;
    }
    if (nvs_get_u8(h, "brightness", &u8) == ESP_OK && u8 >= 16) {
        out->brightness = u8;
    }
    if (nvs_get_u8(h, "car_en", &u8) == ESP_OK) {
        out->carousel_enabled = (u8 != 0);
    }
    if (nvs_get_u16(h, "car_sec", &u16) == ESP_OK && u16 >= 10 && u16 <= 3600) {
        out->carousel_interval_s = u16;
    }
    if (nvs_get_u8(h, "tap_en", &u8) == ESP_OK) {
        out->tap_enabled = (u8 != 0);
    }
    if (nvs_get_u8(h, "tap_sens", &u8) == ESP_OK && u8 <= 2) {
        out->tap_sensitivity = u8;
    }
    if (nvs_get_u8(h, "slp_en", &u8) == ESP_OK) {
        out->sleep_enabled = (u8 != 0);
    }
    if (nvs_get_u8(h, "slp_s", &u8) == ESP_OK && u8 < 24) {
        out->sleep_start_hour = u8;
    }
    if (nvs_get_u8(h, "slp_e", &u8) == ESP_OK && u8 < 24) {
        out->sleep_end_hour = u8;
    }
    if (nvs_get_i8(h, "tz_off", &i8) == ESP_OK && i8 >= -12 && i8 <= 14) {
        out->tz_offset_h = i8;
    }
    if (nvs_get_u8(h, "scene", &u8) == ESP_OK && u8 < LUMI_SCENE_COUNT) {
        out->scene = (lumi_scene_t)u8;
    }
    if (nvs_get_u8(h, "theme_id", &u8) == ESP_OK && u8 <= 3) {
        out->theme_id = u8;
    }
    if (nvs_get_u8(h, "amb_sty", &u8) == ESP_OK && u8 <= 2) {
        out->ambient_style = u8;
    }
    if (nvs_get_u8(h, "sfx_en", &u8) == ESP_OK) {
        out->sfx_enabled = (u8 != 0);
    }

    char tmp[LUMI_MAX_MEMO_SUB];
    read_str(h, "memo_t", tmp, sizeof(out->memo_title));
    if (tmp[0]) strncpy(out->memo_title, tmp, sizeof(out->memo_title) - 1);
    read_str(h, "memo_s", tmp, sizeof(out->memo_sub));
    if (tmp[0]) strncpy(out->memo_sub, tmp, sizeof(out->memo_sub) - 1);

    read_str(h, "last_clip", out->last_clip, sizeof(out->last_clip));
    read_str(h, "wifi_ssid", out->wifi_ssid, sizeof(out->wifi_ssid));
    read_str(h, "wifi_pass", out->wifi_pass, sizeof(out->wifi_pass));
    read_str(h, "dis_clips", out->disabled_clips, sizeof(out->disabled_clips));

    nvs_close(h);
    ESP_LOGI(TAG, "loaded: mode=%d bri=%u car=%d(%us) tap=%d(%u) sleep=%d(%u-%u)",
             (int)out->prism_mode, out->brightness, out->carousel_enabled,
             out->carousel_interval_s, out->tap_enabled, out->tap_sensitivity,
             out->sleep_enabled, out->sleep_start_hour, out->sleep_end_hour);
}

void settings_nvs_save(const lumi_settings_t *in) {
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;

    nvs_set_u8(h, "prism_mode", (uint8_t)in->prism_mode);
    nvs_set_u8(h, "brightness", in->brightness);
    nvs_set_u8(h, "car_en", in->carousel_enabled ? 1 : 0);
    nvs_set_u16(h, "car_sec", in->carousel_interval_s);
    nvs_set_u8(h, "tap_en", in->tap_enabled ? 1 : 0);
    nvs_set_u8(h, "tap_sens", in->tap_sensitivity);
    nvs_set_u8(h, "slp_en", in->sleep_enabled ? 1 : 0);
    nvs_set_u8(h, "slp_s", in->sleep_start_hour);
    nvs_set_u8(h, "slp_e", in->sleep_end_hour);
    nvs_set_i8(h, "tz_off", in->tz_offset_h);
    nvs_set_u8(h, "scene", (uint8_t)in->scene);
    nvs_set_u8(h, "theme_id", in->theme_id);
    nvs_set_u8(h, "amb_sty", in->ambient_style);
    nvs_set_u8(h, "sfx_en", in->sfx_enabled ? 1 : 0);
    nvs_set_str(h, "memo_t", in->memo_title);
    nvs_set_str(h, "memo_s", in->memo_sub);
    nvs_set_str(h, "last_clip", in->last_clip);
    nvs_set_str(h, "wifi_ssid", in->wifi_ssid);
    nvs_set_str(h, "wifi_pass", in->wifi_pass);
    nvs_set_str(h, "dis_clips", in->disabled_clips);

    nvs_commit(h);
    nvs_close(h);
}

void settings_nvs_save_last_clip(const char *clip_name) {
    if (!clip_name) return;
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "last_clip", clip_name);
    nvs_commit(h);
    nvs_close(h);
}

void settings_nvs_save_wifi(const char *ssid, const char *pass) {
    nvs_handle_t h;
    if (nvs_open(NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_str(h, "wifi_ssid", ssid ? ssid : "");
    nvs_set_str(h, "wifi_pass", pass ? pass : "");
    nvs_commit(h);
    nvs_close(h);
}

bool settings_is_clip_disabled(const lumi_settings_t *s, const char *clip_name) {
    if (!s || !clip_name || !clip_name[0] || !s->disabled_clips[0]) return false;
    size_t nlen = strlen(clip_name);
    const char *p = s->disabled_clips;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len == nlen && memcmp(p, clip_name, nlen) == 0) {
            return true;
        }
        if (!nl) break;
        p = nl + 1;
    }
    return false;
}

void settings_set_clip_disabled(lumi_settings_t *s, const char *clip_name, bool disabled) {
    if (!s || !clip_name || !clip_name[0]) return;
    bool cur = settings_is_clip_disabled(s, clip_name);
    if (cur == disabled) return;

    char buf[LUMI_DISABLED_BUF];
    buf[0] = '\0';
    size_t out_pos = 0;

    if (!disabled) {
        /* Rebuild without clip_name */
        size_t nlen = strlen(clip_name);
        const char *p = s->disabled_clips;
        while (*p) {
            const char *nl = strchr(p, '\n');
            size_t len = nl ? (size_t)(nl - p) : strlen(p);
            if (!(len == nlen && memcmp(p, clip_name, nlen) == 0) && len > 0) {
                if (out_pos > 0 && out_pos + 1 < sizeof(buf)) buf[out_pos++] = '\n';
                if (out_pos + len < sizeof(buf)) {
                    memcpy(buf + out_pos, p, len);
                    out_pos += len;
                    buf[out_pos] = '\0';
                }
            }
            if (!nl) break;
            p = nl + 1;
        }
        memcpy(s->disabled_clips, buf, sizeof(s->disabled_clips));
    } else {
        /* Append clip_name */
        size_t cur_len = strlen(s->disabled_clips);
        size_t add_len = strlen(clip_name);
        size_t need = (cur_len > 0 ? 1 : 0) + add_len + 1;
        if (cur_len + need <= sizeof(s->disabled_clips)) {
            if (cur_len > 0) s->disabled_clips[cur_len++] = '\n';
            memcpy(s->disabled_clips + cur_len, clip_name, add_len + 1);
        }
    }
}

void settings_nvs_to_json(const lumi_settings_t *s, cJSON *dst) {
    if (!s || !dst) return;
    cJSON_AddNumberToObject(dst, "prism_mode", (int)s->prism_mode);
    cJSON_AddNumberToObject(dst, "brightness", s->brightness);
    cJSON_AddBoolToObject(dst, "carousel_enabled", s->carousel_enabled);
    cJSON_AddNumberToObject(dst, "carousel_interval_s", s->carousel_interval_s);
    cJSON_AddBoolToObject(dst, "tap_enabled", s->tap_enabled);
    cJSON_AddNumberToObject(dst, "tap_sensitivity", s->tap_sensitivity);
    cJSON_AddBoolToObject(dst, "sleep_enabled", s->sleep_enabled);
    cJSON_AddNumberToObject(dst, "sleep_start_hour", s->sleep_start_hour);
    cJSON_AddNumberToObject(dst, "sleep_end_hour", s->sleep_end_hour);
    cJSON_AddNumberToObject(dst, "tz_offset_h", s->tz_offset_h);
    cJSON_AddNumberToObject(dst, "scene", (int)s->scene);
    cJSON_AddNumberToObject(dst, "theme_id", s->theme_id);
    cJSON_AddNumberToObject(dst, "ambient_style", s->ambient_style);
    cJSON_AddBoolToObject(dst, "sfx_enabled", s->sfx_enabled);
    cJSON_AddStringToObject(dst, "memo_title", s->memo_title);
    cJSON_AddStringToObject(dst, "memo_sub", s->memo_sub);
    cJSON_AddStringToObject(dst, "wifi_ssid", s->wifi_ssid);
}

void settings_nvs_apply_json(lumi_settings_t *s, const cJSON *src) {
    if (!s || !src) return;
    const cJSON *v;
    if ((v = cJSON_GetObjectItem(src, "prism_mode")) && cJSON_IsNumber(v)) {
        if (v->valueint >= 0 && v->valueint < PRISM_MODE_COUNT) s->prism_mode = (prism_mode_t)v->valueint;
    }
    if ((v = cJSON_GetObjectItem(src, "brightness")) && cJSON_IsNumber(v)) {
        int b = v->valueint;
        if (b < 16) b = 16; else if (b > 255) b = 255;
        s->brightness = (uint8_t)b;
    }
    if ((v = cJSON_GetObjectItem(src, "carousel_enabled")) && cJSON_IsBool(v)) {
        s->carousel_enabled = cJSON_IsTrue(v);
    }
    if ((v = cJSON_GetObjectItem(src, "carousel_interval_s")) && cJSON_IsNumber(v)) {
        int sec = v->valueint;
        if (sec < 10) sec = 10; else if (sec > 3600) sec = 3600;
        s->carousel_interval_s = (uint16_t)sec;
    }
    if ((v = cJSON_GetObjectItem(src, "tap_enabled")) && cJSON_IsBool(v)) {
        s->tap_enabled = cJSON_IsTrue(v);
    }
    if ((v = cJSON_GetObjectItem(src, "tap_sensitivity")) && cJSON_IsNumber(v)) {
        if (v->valueint >= 0 && v->valueint <= 2) s->tap_sensitivity = (uint8_t)v->valueint;
    }
    if ((v = cJSON_GetObjectItem(src, "sleep_enabled")) && cJSON_IsBool(v)) {
        s->sleep_enabled = cJSON_IsTrue(v);
    }
    if ((v = cJSON_GetObjectItem(src, "sleep_start_hour")) && cJSON_IsNumber(v)) {
        if (v->valueint >= 0 && v->valueint < 24) s->sleep_start_hour = (uint8_t)v->valueint;
    }
    if ((v = cJSON_GetObjectItem(src, "sleep_end_hour")) && cJSON_IsNumber(v)) {
        if (v->valueint >= 0 && v->valueint < 24) s->sleep_end_hour = (uint8_t)v->valueint;
    }
    if ((v = cJSON_GetObjectItem(src, "tz_offset_h")) && cJSON_IsNumber(v)) {
        if (v->valueint >= -12 && v->valueint <= 14) s->tz_offset_h = (int8_t)v->valueint;
    }
    if ((v = cJSON_GetObjectItem(src, "scene")) && cJSON_IsNumber(v)) {
        if (v->valueint >= 0 && v->valueint < LUMI_SCENE_COUNT) s->scene = (lumi_scene_t)v->valueint;
    }
    if ((v = cJSON_GetObjectItem(src, "theme_id")) && cJSON_IsNumber(v)) {
        if (v->valueint >= 0 && v->valueint <= 3) s->theme_id = (uint8_t)v->valueint;
    }
    if ((v = cJSON_GetObjectItem(src, "ambient_style")) && cJSON_IsNumber(v)) {
        if (v->valueint >= 0 && v->valueint <= 2) s->ambient_style = (uint8_t)v->valueint;
    }
    if ((v = cJSON_GetObjectItem(src, "sfx_enabled")) && cJSON_IsBool(v)) {
        s->sfx_enabled = cJSON_IsTrue(v);
    }
    if ((v = cJSON_GetObjectItem(src, "memo_title")) && cJSON_IsString(v)) {
        snprintf(s->memo_title, sizeof(s->memo_title), "%.39s", v->valuestring);
    }
    if ((v = cJSON_GetObjectItem(src, "memo_sub")) && cJSON_IsString(v)) {
        snprintf(s->memo_sub, sizeof(s->memo_sub), "%.47s", v->valuestring);
    }
}
