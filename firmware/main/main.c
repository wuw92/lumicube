#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_log.h"

#include "settings_nvs.h"
#include "board_hal.h"
#include "storage_mgr.h"
#include "prism_player.h"
#include "gfx.h"
#include "jellyfish.h"
#include "flame.h"
#include "ondevice_ui.h"
#include "wifi_web.h"
#include "serial_prov.h"

static const char *TAG = "lumicube";

#define HUD_SHOW_US         3000000LL  /* 3.0 s auto-hide */
#define TOAST_SHOW_US       2000000LL  /* 2.0 s toast */
#define WIFI_CARD_SHOW_US   6000000LL  /* 6.0 s banner when toggling Wi-Fi on */

static lumi_settings_t s_settings;
static int64_t s_save_due_us;

/* Cross-task flags from wifi_web HTTP handlers */
static volatile bool s_req_reload = false;
static volatile bool s_req_settings = false;
static volatile bool s_req_reboot = false;
static volatile bool s_req_poweroff = false;
static volatile bool s_req_play = false;
static char s_req_play_name[LUMI_MAX_CLIP_NAME];

static jellyfish_state_t *s_jelly = NULL;
static flame_state_t *s_flame = NULL;
static ondevice_ui_t s_ui;
static int64_t s_fade_start_us = 0;
static bool s_tap_pending = false;
static int64_t s_hud_until_us = 0;
static int64_t s_toast_until_us = 0;
static int64_t s_wifi_card_until_us = 0;
static char s_toast_l1[40];
static char s_toast_l2[40];
static bool s_manual_wake = false;
static int s_last_sleep_hour = -1;

static void show_toast(int64_t now_us, const char *l1, const char *l2) {
    snprintf(s_toast_l1, sizeof(s_toast_l1), "%.39s", l1 ? l1 : "");
    snprintf(s_toast_l2, sizeof(s_toast_l2), "%.39s", l2 ? l2 : "");
    s_toast_until_us = now_us + TOAST_SHOW_US;
}

static bool is_in_sleep_window(int hour, uint8_t start_h, uint8_t end_h) {
    if (start_h == end_h) return false;
    if (start_h < end_h) {
        return hour >= start_h && hour < end_h;
    }
    return hour >= start_h || hour < end_h;
}

static void save_pending(void) {
    if (!s_save_due_us) return;
    settings_nvs_save(&s_settings);
    s_save_due_us = 0;
}

static void apply_settings(void) {
    display_co5300_set_prism_mode(s_settings.prism_mode);
    display_co5300_set_brightness(s_settings.brightness);
    audio_sfx_set_enabled(s_settings.sfx_enabled);
}

static void next_clip(int64_t now_us) {
    if (prism_player_next(&s_settings, false)) {
        show_toast(now_us, "NEXT CLIP", prism_player_current_name());
    } else {
        show_toast(now_us, "NO CLIPS", "HOLD BOOT FOR WI-FI");
    }
}

static void primary_action(int64_t now_us) {
    if (s_settings.scene == LUMI_SCENE_PLAYER) {
        next_clip(now_us);
        return;
    }
    if (s_settings.scene == LUMI_SCENE_FLAME && s_flame &&
        s_flame->mode == FLAME_STATE_EXTINGUISHED) {
        flame_ignite(s_flame);
        return;
    }
    if (s_settings.scene == LUMI_SCENE_JELLYFISH && s_jelly) jellyfish_startle(s_jelly);
    int themes = s_settings.scene == LUMI_SCENE_CLOCK ? 4 : 3;
    s_settings.theme_id = (s_settings.theme_id + 1) % themes;
    s_save_due_us = now_us + 600000;
}

static bool handle_button(button_event_t ev, int64_t now_us) {
    ondevice_ui_action_t act = ondevice_ui_handle(&s_ui, &s_settings, ev, now_us);
    if (act == UI_ACT_NONE) return false;
    if (ev != BTN_EV_NONE && display_co5300_is_asleep()) {
        display_co5300_wake();
        s_manual_wake = true;
    }
    if (act != UI_ACT_GLANCE) s_hud_until_us = 0;
    s_toast_until_us = 0;
    s_wifi_card_until_us = 0;
    switch (act) {
        case UI_ACT_SCENE:
            s_tap_pending = false;
            s_save_due_us = now_us + 600000;
            break;
        case UI_ACT_PRIMARY:
            primary_action(now_us);
            break;
        case UI_ACT_APPLY:
            apply_settings();
            s_save_due_us = now_us;
            break;
        case UI_ACT_CLOSE:
            save_pending();
            break;
        case UI_ACT_WIFI:
            if (wifi_web_is_active()) {
                wifi_web_stop();
                show_toast(now_us, "WI-FI OFF", NULL);
            } else {
                wifi_web_start();
                s_wifi_card_until_us = now_us + WIFI_CARD_SHOW_US;
            }
            break;
        case UI_ACT_GLANCE:
            s_hud_until_us = now_us < s_hud_until_us ? 0 : now_us + HUD_SHOW_US;
            break;
        default:
            break;
    }
    if (ev != BTN_EV_NONE) audio_sfx_play(act == UI_ACT_APPLY ? AUDIO_SFX_BRIGHT : AUDIO_SFX_TAP);
    return true;
}

/* ===== wifi_web hooks ===== */

static void hook_before_file_modify(const char *clip_name) {
    if (clip_name && strcmp(clip_name, prism_player_current_name()) == 0) {
        prism_player_close_active();
    }
}

static void hook_clips_changed(void) {
    s_req_reload = true;
}

static void hook_play_clip(const char *clip_name) {
    if (!clip_name) return;
    strncpy(s_req_play_name, clip_name, sizeof(s_req_play_name) - 1);
    s_req_play_name[sizeof(s_req_play_name) - 1] = '\0';
    s_req_play = true;
}

static void hook_settings_changed(void) {
    s_req_settings = true;
}

static void hook_reboot(void) {
    s_req_reboot = true;
}

static void hook_poweroff(void) {
    s_req_poweroff = true;
}

static void hook_get_runtime_info(wifi_runtime_info_t *out) {
    if (!out) return;
    int64_t now = esp_timer_get_time();
    out->bat = pmu_axp2101_read_battery(now);
    out->rtc = rtc_pcf85063_read(now);
    strncpy(out->current_clip, prism_player_current_name(), sizeof(out->current_clip) - 1);
    out->current_clip[sizeof(out->current_clip) - 1] = '\0';
}

/* ===== Poweroff sequence ===== */

static void do_soft_poweroff(uint16_t *fb) {
    save_pending();
    ESP_LOGI(TAG, "performing true AXP2101 soft poweroff");
    audio_sfx_play(AUDIO_SFX_SHUTDOWN);
    if (display_co5300_is_asleep()) display_co5300_wake();
    gfx_render_shutdown(fb);
    display_co5300_flush(fb);
    wifi_web_stop();
    prism_player_close_active();
    vTaskDelay(pdMS_TO_TICKS(900));
    display_co5300_sleep();
    vTaskDelay(pdMS_TO_TICKS(100));
    pmu_axp2101_poweroff();
    /* If powered via USB and PMU stays alive, wait indefinitely */
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

void app_main(void) {
    ESP_LOGI(TAG, "=== LumiCube booting ===");

    settings_nvs_init();
    settings_nvs_load(&s_settings);

    board_hal_init(s_settings.prism_mode, s_settings.brightness);
    audio_sfx_set_enabled(s_settings.sfx_enabled);
    audio_sfx_play(AUDIO_SFX_BOOT);
    storage_mgr_init();

    size_t fb_bytes = (size_t)PANEL_WIDTH * PANEL_HEIGHT * sizeof(uint16_t);
    uint16_t *fb = heap_caps_aligned_alloc(16, fb_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!fb) {
        ESP_LOGE(TAG, "failed to allocate PSRAM framebuffer");
        return;
    }
    gfx_clear(fb);

    prism_player_init();
    prism_player_reload_playlist(&s_settings);

    const wifi_web_hooks_t hooks = {
        .on_before_file_modify = hook_before_file_modify,
        .on_clips_changed      = hook_clips_changed,
        .on_play_clip          = hook_play_clip,
        .on_settings_changed   = hook_settings_changed,
        .on_request_reboot     = hook_reboot,
        .on_request_poweroff   = hook_poweroff,
        .get_runtime_info      = hook_get_runtime_info,
    };
    wifi_web_init(&s_settings, &hooks);

    const serial_prov_hooks_t sp_hooks = {
        .on_settings_changed = hook_settings_changed,
    };
    serial_prov_start(&sp_hooks);

    s_jelly = heap_caps_calloc(1, sizeof(jellyfish_state_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_jelly) jellyfish_init(s_jelly);
    s_flame = heap_caps_calloc(1, sizeof(flame_state_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_flame) flame_init(s_flame);

    int64_t next_frame_us = esp_timer_get_time();
    int64_t last_frame_us = next_frame_us;
    s_fade_start_us = next_frame_us;

    while (1) {
        int64_t now_us = esp_timer_get_time();

        /* 1. Process remote requests from Web UI */
        if (s_req_poweroff) {
            do_soft_poweroff(fb);
        }
        if (s_req_reboot) {
            save_pending();
            vTaskDelay(pdMS_TO_TICKS(400));
            esp_restart();
        }
        if (s_req_settings) {
            s_req_settings = false;
            apply_settings();
            audio_sfx_play(AUDIO_SFX_MODE);
            show_toast(now_us, "SETTINGS SAVED", NULL);
        }
        if (s_req_reload) {
            s_req_reload = false;
            prism_player_reload_playlist(&s_settings);
        }
        if (s_req_play) {
            s_req_play = false;
            if (s_settings.scene != LUMI_SCENE_PLAYER) {
                s_settings.scene = LUMI_SCENE_PLAYER;
                settings_nvs_save(&s_settings);
            }
            prism_player_reload_playlist(&s_settings);
            if (prism_player_play_by_name(s_req_play_name, &s_settings)) {
                if (display_co5300_is_asleep()) display_co5300_wake();
                show_toast(now_us, "PLAYING", s_req_play_name);
            }
        }

        if (wifi_web_poll() && !s_ui.settings_open) {
            s_wifi_card_until_us = now_us + WIFI_CARD_SHOW_US;
        }

        /* 2. Apply queued keys in order, without waiting for the next clip frame. */
        pwr_key_event_t pwr = pmu_axp2101_poll_pwr_key(now_us);
        if (pwr == PWR_KEY_LONG) do_soft_poweroff(fb);
        button_event_t ev;
        while ((ev = buttons_poll()) != BTN_EV_NONE) {
            handle_button(ev, now_us);
            next_frame_us = now_us;
        }
        if (handle_button(pwr == PWR_KEY_SHORT ? BTN_EV_PWR_SHORT : BTN_EV_NONE, now_us)) {
            next_frame_us = now_us;
        }
        if (!s_ui.settings_open && now_us >= s_save_due_us) save_pending();

        /* 3. Poll IMU tap & CST9220 touch when awake */
        if (!display_co5300_is_asleep() && !s_ui.settings_open) {
            if (s_settings.tap_enabled && imu_qmi8658_poll_tap(now_us, s_settings.tap_sensitivity)) {
                if (s_settings.scene == LUMI_SCENE_JELLYFISH || s_settings.scene == LUMI_SCENE_FLAME) {
                    s_tap_pending = true;
                    audio_sfx_play(AUDIO_SFX_TAP);
                } else if (s_settings.scene == LUMI_SCENE_PLAYER) {
                    audio_sfx_play(AUDIO_SFX_TAP);
                    next_clip(now_us);
                }
            }

            bool touch_locked = (s_settings.prism_mode != PRISM_MODE_DIRECT);
            touch_event_t tev = touch_cst9220_poll(touch_locked, now_us);
            if (s_settings.scene == LUMI_SCENE_PLAYER && tev.gesture == TOUCH_GESTURE_SWIPE_LEFT) {
                next_clip(now_us);
            } else if (s_settings.scene == LUMI_SCENE_PLAYER && tev.gesture == TOUCH_GESTURE_SWIPE_RIGHT) {
                if (prism_player_prev(&s_settings, false)) {
                    show_toast(now_us, "PREV CLIP", prism_player_current_name());
                }
            } else if (tev.gesture == TOUCH_GESTURE_TAP) {
                handle_button(BTN_EV_PWR_SHORT, now_us);
            }
        }

        /* 4. Scheduled sleep & battery protection */
        rtc_time_t rtc = rtc_pcf85063_read(now_us);
        battery_status_t bat = pmu_axp2101_read_battery(now_us);

        if (s_settings.sleep_enabled && rtc.valid) {
            if (rtc.hour != s_last_sleep_hour) {
                s_last_sleep_hour = rtc.hour;
                s_manual_wake = false;
            }
            bool want_sleep = is_in_sleep_window(rtc.hour, s_settings.sleep_start_hour, s_settings.sleep_end_hour);
            if (want_sleep && !s_manual_wake && !display_co5300_is_asleep() && !wifi_web_is_active()) {
                display_co5300_sleep();
            } else if (!want_sleep && display_co5300_is_asleep()) {
                display_co5300_wake();
            }
        }

        if (bat.valid && !bat.charging && !bat.vbus_good && bat.percent <= 3) {
            ESP_LOGW(TAG, "critical low battery (%u%%) -> poweroff", bat.percent);
            do_soft_poweroff(fb);
        }

        if (display_co5300_is_asleep()) {
            if (s_settings.scene == LUMI_SCENE_JELLYFISH ||
                s_settings.scene == LUMI_SCENE_FLAME) {
                audio_mic_state_t mic_wake;
                audio_mic_get_state(&mic_wake);
                if (mic_wake.peak_pulse > 0.85f) {
                    display_co5300_wake();
                    s_manual_wake = true;
                    s_fade_start_us = now_us;
                    continue;
                }
            }
            vTaskDelay(pdMS_TO_TICKS(50));
            next_frame_us = esp_timer_get_time();
            last_frame_us = next_frame_us;
            continue;
        }

        /* 5. Render frame */
        if (now_us >= next_frame_us) {
            int64_t period_us = 55555;
            wifi_status_t wst = wifi_web_get_status();
            float t_sec = (float)now_us / 1000000.0f;
            float dt_sec = (float)(now_us - last_frame_us) / 1000000.0f;
            if (dt_sec < 0.005f || dt_sec > 0.15f) dt_sec = 0.04f;
            last_frame_us = now_us;

            bool tap_now = s_tap_pending;
            s_tap_pending = false;

            if (s_settings.scene == LUMI_SCENE_JELLYFISH && s_jelly) {
                audio_mic_state_t mic;
                audio_mic_get_state(&mic);
                jellyfish_input_t jin = {
                    .mic_energy  = mic.energy,
                    .mic_bass    = mic.bass,
                    .mic_pan     = mic.pan,
                    .mic_pulse   = mic.peak_pulse,
                    .mic_blow    = mic.blow,
                    .tap_trigger = tap_now,
                    .palette_id  = s_settings.theme_id,
                    .rtc         = &rtc,
                };
                jellyfish_step_and_render(s_jelly, fb, dt_sec, t_sec, &jin);
                period_us = 50000; /* 20 fps — leaves generous headroom for buttons/IMU */
            } else if (s_settings.scene == LUMI_SCENE_FLAME && s_flame) {
                audio_mic_state_t mic;
                audio_mic_get_state(&mic);
                flame_input_t fin = {
                    .mic_blow    = mic.blow,
                    .mic_energy  = mic.energy,
                    .mic_pan     = mic.pan,
                    .tap_trigger = tap_now,
                    .chem_id     = s_settings.theme_id,
                    .rtc         = &rtc,
                };
                flame_step_and_render(s_flame, fb, dt_sec, t_sec, &fin);
                period_us = 50000; /* 20 fps */
            } else if (s_settings.scene == LUMI_SCENE_CLOCK) {
                gfx_render_clock(fb, t_sec, &rtc, &bat, s_settings.theme_id);
                period_us = 50000; /* 20 fps */
            } else if (!prism_player_step(fb, now_us, &s_settings, &period_us)) {
                /* No clips loaded: render built-in procedural holographic standby animation */
                gfx_render_standby(fb, t_sec, wst.active, wst.ap_mode, wst.ssid, wst.ip);
                period_us = 40000; /* 25 fps smooth vector standby */
            }

            /* Fade in only on boot/wake; scene changes should be visible immediately. */
            int64_t fade_dt = now_us - s_fade_start_us;
            if (fade_dt >= 0 && fade_dt < 260000LL) {
                uint8_t ffac = (uint8_t)((fade_dt * 255LL) / 260000LL);
                gfx_scale_brightness(fb, ffac);
            }

            /* Overlays: On-device zero-web UI takes priority */
            if (s_ui.settings_open || now_us < s_ui.expire_us) {
                const char *wifi = !wst.active ? "OFF" : wst.ap_mode ? "AP" :
                                   wst.sta_connected ? "ON" : "JOINING";
                ondevice_ui_render(fb, &s_ui, &s_settings, wifi, now_us);
            } else if (now_us < s_wifi_card_until_us && wst.active) {
                gfx_render_wifi_card(fb, wst.ap_mode, wst.ssid, wst.ip);
            } else if (now_us < s_hud_until_us) {
                hud_info_t hi = {
                    .bat           = bat,
                    .rtc           = rtc,
                    .prism_mode    = s_settings.prism_mode,
                    .brightness    = s_settings.brightness,
                    .clip_name     = s_settings.scene == LUMI_SCENE_PLAYER ? prism_player_current_name() : NULL,
                    .clip_index    = prism_player_current_index(),
                    .clip_count    = prism_player_clip_count(),
                    .wifi_on       = wst.active,
                    .wifi_ap_mode  = wst.ap_mode,
                    .wifi_ssid     = wst.ssid,
                    .wifi_ip       = wst.ip,
                    .sleep_enabled = s_settings.sleep_enabled,
                    .sleep_start   = s_settings.sleep_start_hour,
                    .sleep_end     = s_settings.sleep_end_hour,
                };
                gfx_render_hud(fb, &hi);
            } else if (now_us < s_toast_until_us) {
                gfx_render_toast(fb, s_toast_l1, s_toast_l2);
            } else if (bat.valid && !bat.charging && bat.percent <= 12) {
                gfx_render_low_battery(fb, bat.percent);
            }

            display_co5300_flush(fb);

            next_frame_us += period_us;
            int64_t after_us = esp_timer_get_time();
            if (next_frame_us < after_us - period_us) {
                next_frame_us = after_us;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
