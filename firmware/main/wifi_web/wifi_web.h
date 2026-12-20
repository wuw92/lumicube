#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "settings_nvs.h"
#include "pmu_axp2101.h"
#include "rtc_pcf85063.h"

typedef struct {
    bool active;
    bool ap_mode;
    bool sta_connected;
    char ssid[LUMI_MAX_SSID];
    char ip[20];
} wifi_status_t;

typedef struct {
    battery_status_t bat;
    rtc_time_t rtc;
    char current_clip[LUMI_MAX_CLIP_NAME];
} wifi_runtime_info_t;

typedef struct {
    void (*on_before_file_modify)(const char *clip_name);
    void (*on_clips_changed)(void);
    void (*on_play_clip)(const char *clip_name);
    void (*on_settings_changed)(void);
    void (*on_signal)(const char *label, uint16_t color_rgb565, int ttl_sec, bool play_sfx);
    void (*on_request_reboot)(void);
    void (*on_request_poweroff)(void);
    void (*get_runtime_info)(wifi_runtime_info_t *out);
} wifi_web_hooks_t;

typedef struct {
    char ssid[LUMI_MAX_SSID];
    int8_t rssi;
    bool secure;
} wifi_scan_ap_t;

void wifi_web_init(lumi_settings_t *settings, const wifi_web_hooks_t *hooks);
void wifi_web_start(void);
void wifi_web_stop(void);
bool wifi_web_is_active(void);
wifi_status_t wifi_web_get_status(void);
bool wifi_web_connect_sta_sync(const char *ssid, const char *pass,
                               char *out_ip, size_t ip_sz, int timeout_ms);
int wifi_web_scan_sync(wifi_scan_ap_t *out, int max_count);
