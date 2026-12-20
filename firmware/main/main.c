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
#include "holocore.h"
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
static board_caps_t s_caps;

/* Cross-task flags from wifi_web HTTP handlers */
static volatile bool s_req_reload = false;
static volatile bool s_req_settings = false;
static volatile bool s_req_reboot = false;
static volatile bool s_req_poweroff = false;
static volatile bool s_req_play = false;
static char s_req_play_name[LUMI_MAX_CLIP_NAME];

/* V4/V5: HoloCore, Living Jellyfish, Sealed Flame & Zero-Web On-Device UI */
static holocore_state_t s_holocore;
static jellyfish_state_t *s_jelly = NULL;
static flame_state_t *s_flame = NULL;
static ondevice_ui_t s_ui;
static int64_t s_fade_start_us = 0;
static bool s_tap_pending = false;
static volatile bool s_req_signal = false;
static char s_sig_label[40];
static uint16_t s_sig_color = 0;
static int s_sig_ttl_s = 0;
static bool s_sig_sfx = false;
static int64_t s_sig_until_us = 0;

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

static uint8_t next_brightness_preset(uint8_t cur) {
    /* Night (55) -> Low (115) -> Med (185) -> High (255) */
    if (cur < 85)  return 115;
    if (cur < 150) return 185;
    if (cur < 220) return 255;
    return 55;
}

static const char *brightness_label(uint8_t b) {
    if (b <= 70)  return "NIGHT";
    if (b <= 135) return "LOW";
    if (b <= 210) return "MEDIUM";
    return "HIGH";
}

static const char *prism_mode_str(prism_mode_t m) {
    switch (m) {
        case PRISM_MODE_USB_SIDE: return "PRISM: USB SIDE";
        case PRISM_MODE_DIRECT:   return "DIRECT VIEW";
        case PRISM_MODE_KEY_SIDE:
        default:                  return "PRISM: KEY SIDE";
    }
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

static void hook_signal(const char *label, uint16_t color_rgb565, int ttl_sec, bool play_sfx) {
    snprintf(s_sig_label, sizeof(s_sig_label), "%.39s", label ? label : "SIGNAL");
    s_sig_color = color_rgb565;
    s_sig_ttl_s = ttl_sec;
    s_sig_sfx = play_sfx;
    s_req_signal = true;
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

static void cycle_ambient_style(int64_t now_us, const char *toast_title, audio_sfx_id_t sfx) {
    static const char *anames[3] = { "AURORA ORBIT", "WARP STARFIELD", "HOLOGRAM VINYL" };
    s_settings.ambient_style = (uint8_t)((s_settings.ambient_style + 1) % 3);
    settings_nvs_save(&s_settings);
    audio_sfx_play(sfx);
    show_toast(now_us, toast_title, anames[s_settings.ambient_style]);
}

/* ===== Poweroff sequence ===== */

static void do_soft_poweroff(uint16_t *fb) {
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

    s_caps = board_hal_init(s_settings.prism_mode, s_settings.brightness);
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
        .on_signal             = hook_signal,
        .on_request_reboot     = hook_reboot,
        .on_request_poweroff   = hook_poweroff,
        .get_runtime_info      = hook_get_runtime_info,
    };
    wifi_web_init(&s_settings, &hooks);

    const serial_prov_hooks_t sp_hooks = {
        .on_settings_changed = hook_settings_changed,
    };
    serial_prov_start(&s_settings, &sp_hooks);

    holocore_init(&s_holocore);
    ondevice_ui_init(&s_ui);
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
        if (s_req_signal) {
            s_req_signal = false;
            if (s_sig_ttl_s <= 0) {
                s_sig_until_us = 0;
            } else {
                s_sig_until_us = now_us + (int64_t)s_sig_ttl_s * 1000000LL;
                if (display_co5300_is_asleep()) {
                    display_co5300_wake();
                    s_manual_wake = true;
                }
                holocore_trigger_ripple(&s_holocore, s_sig_color);
                if (s_sig_sfx) audio_sfx_play(AUDIO_SFX_MODE);
            }
        }
        if (s_req_poweroff) {
            do_soft_poweroff(fb);
        }
        if (s_req_reboot) {
            vTaskDelay(pdMS_TO_TICKS(400));
            esp_restart();
        }
        if (s_req_settings) {
            s_req_settings = false;
            display_co5300_set_prism_mode(s_settings.prism_mode);
            display_co5300_set_brightness(s_settings.brightness);
            audio_sfx_set_enabled(s_settings.sfx_enabled);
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

        /* 2. Poll PWR key (AXP2101) */
        pwr_key_event_t pwr = pmu_axp2101_poll_pwr_key(now_us);
        if (pwr == PWR_KEY_LONG) {
            do_soft_poweroff(fb);
        } else if (pwr == PWR_KEY_SHORT) {
            if (display_co5300_is_asleep()) {
                display_co5300_wake();
                s_manual_wake = true;
                s_hud_until_us = now_us + HUD_SHOW_US;
            } else if (now_us < s_hud_until_us) {
                s_hud_until_us = 0;
            } else {
                s_hud_until_us = now_us + HUD_SHOW_US;
            }
        }

        /* 3. Poll physical buttons (KEY3 & BOOT) — Two-Button Zero-Web On-Device UI */
        if (ondevice_ui_tick(&s_ui, &s_settings, now_us) == UI_ACT_CONFIRMED) {
            settings_nvs_save(&s_settings);
        }

        button_event_t bev = buttons_poll(now_us);
        if (bev != BTN_EV_NONE && display_co5300_is_asleep()) {
            display_co5300_wake();
            s_manual_wake = true;
        }

        bool req_toggle_wifi = false;

        if (ondevice_ui_is_open(&s_ui)) {
            if (bev == BTN_EV_KEY3_SHORT) {
                ondevice_ui_action_t act = ondevice_ui_on_key3_short(&s_ui, &s_settings, now_us);
                audio_sfx_play(AUDIO_SFX_TAP);
                if (act == UI_ACT_PREVIEW_CHANGED) s_fade_start_us = now_us;
            } else if (bev == BTN_EV_BOOT_SHORT) {
                ondevice_ui_action_t act = ondevice_ui_on_boot_short(&s_ui, &s_settings, now_us);
                if (act == UI_ACT_CONFIRMED) {
                    display_co5300_set_prism_mode(s_settings.prism_mode);
                    display_co5300_set_brightness(s_settings.brightness);
                    audio_sfx_set_enabled(s_settings.sfx_enabled);
                    settings_nvs_save(&s_settings);
                    audio_sfx_play(AUDIO_SFX_MODE);
                } else if (act == UI_ACT_TOGGLE_WIFI) {
                    req_toggle_wifi = true;
                }
            } else if (bev == BTN_EV_KEY3_LONG || bev == BTN_EV_KEY3_DOUBLE) {
                ondevice_ui_close(&s_ui, &s_settings, false);
                settings_nvs_save(&s_settings);
                audio_sfx_play(AUDIO_SFX_TAP);
            } else if (bev == BTN_EV_BOOT_LONG) {
                ondevice_ui_close(&s_ui, &s_settings, false);
                req_toggle_wifi = true;
            }
        } else {
            switch (bev) {
                case BTN_EV_KEY3_SHORT:
                    if (s_settings.scene == LUMI_SCENE_JELLYFISH) {
                        s_settings.theme_id = (uint8_t)((s_settings.theme_id + 1) % 3);
                        settings_nvs_save(&s_settings);
                        if (s_jelly) jellyfish_startle(s_jelly);
                        audio_sfx_play(AUDIO_SFX_TAP);
                    } else if (s_settings.scene == LUMI_SCENE_FLAME) {
                        if (s_flame && s_flame->mode == FLAME_STATE_EXTINGUISHED) {
                            flame_ignite(s_flame);
                            audio_sfx_play(AUDIO_SFX_BRIGHT);
                        } else {
                            s_settings.theme_id = (uint8_t)((s_settings.theme_id + 1) % 3);
                            settings_nvs_save(&s_settings);
                            audio_sfx_play(AUDIO_SFX_MODE);
                        }
                    } else if (s_settings.scene == LUMI_SCENE_PLAYER) {
                        if (prism_player_next(&s_settings, false)) {
                            audio_sfx_play(AUDIO_SFX_TAP);
                            show_toast(now_us, "NEXT CLIP", prism_player_current_name());
                        } else {
                            show_toast(now_us, "NO CLIPS", "Double-click KEY3 for exhibits");
                        }
                    } else if (s_settings.scene == LUMI_SCENE_AMBIENT) {
                        cycle_ambient_style(now_us, "AMBIENT", AUDIO_SFX_MODE);
                    } else {
                        static const char *tnames[4] = { "CYAN", "AMBER GOLD", "CYBER VIOLET", "PURE WHITE" };
                        s_settings.theme_id = (uint8_t)((s_settings.theme_id + 1) % 4);
                        settings_nvs_save(&s_settings);
                        if (s_settings.scene == LUMI_SCENE_HOLOCORE) {
                            holocore_trigger_ripple(&s_holocore, 0);
                        }
                        audio_sfx_play(AUDIO_SFX_MODE);
                        show_toast(now_us, "THEME", tnames[s_settings.theme_id]);
                    }
                    break;

                case BTN_EV_KEY3_DOUBLE:
                    s_hud_until_us = 0;
                    s_toast_until_us = 0;
                    ondevice_ui_open_picker(&s_ui, s_settings.scene, now_us);
                    audio_sfx_play(AUDIO_SFX_MODE);
                    break;

                case BTN_EV_KEY3_LONG:
                    s_hud_until_us = 0;
                    s_toast_until_us = 0;
                    ondevice_ui_open_settings(&s_ui, now_us);
                    audio_sfx_play(AUDIO_SFX_MODE);
                    break;

                case BTN_EV_BOOT_SHORT: {
                    s_settings.brightness = next_brightness_preset(s_settings.brightness);
                    display_co5300_set_brightness(s_settings.brightness);
                    settings_nvs_save(&s_settings);
                    audio_sfx_play(AUDIO_SFX_BRIGHT);
                    char bstr[24];
                    snprintf(bstr, sizeof(bstr), "%s (%u%%)",
                             brightness_label(s_settings.brightness),
                             (unsigned)(s_settings.brightness * 100 / 255));
                    show_toast(now_us, "BRIGHTNESS", bstr);
                    break;
                }

                case BTN_EV_BOOT_LONG:
                    req_toggle_wifi = true;
                    break;

                default:
                    break;
            }
        }

        if (req_toggle_wifi) {
            if (wifi_web_is_active()) {
                wifi_web_stop();
                s_wifi_card_until_us = 0;
                show_toast(now_us, "WI-FI OFF", "Power saving mode");
            } else {
                show_toast(now_us, "STARTING WI-FI...", NULL);
                gfx_render_toast(fb, "STARTING WI-FI...", NULL);
                display_co5300_flush(fb);
                wifi_web_start();
                now_us = esp_timer_get_time();
                s_wifi_card_until_us = now_us + WIFI_CARD_SHOW_US;
            }
        }

        /* 4. Poll IMU tap & CST9220 touch when awake */
        if (!display_co5300_is_asleep() && !ondevice_ui_is_open(&s_ui)) {
            if (s_settings.tap_enabled && imu_qmi8658_poll_tap(now_us, s_settings.tap_sensitivity)) {
                if (s_settings.scene == LUMI_SCENE_JELLYFISH || s_settings.scene == LUMI_SCENE_FLAME) {
                    s_tap_pending = true;
                    audio_sfx_play(AUDIO_SFX_TAP);
                } else if (s_settings.scene == LUMI_SCENE_HOLOCORE) {
                    holocore_trigger_ripple(&s_holocore, 0);
                    audio_sfx_play(AUDIO_SFX_TAP);
                } else if (s_settings.scene == LUMI_SCENE_AMBIENT) {
                    cycle_ambient_style(now_us, "TAP -> AMBIENT", AUDIO_SFX_TAP);
                } else if (prism_player_next(&s_settings, false)) {
                    audio_sfx_play(AUDIO_SFX_TAP);
                    show_toast(now_us, "TAP -> NEXT", prism_player_current_name());
                }
            }

            bool touch_locked = (s_settings.prism_mode != PRISM_MODE_DIRECT);
            touch_event_t tev = touch_cst9220_poll(touch_locked, now_us);
            if (tev.gesture == TOUCH_GESTURE_SWIPE_LEFT) {
                if (prism_player_next(&s_settings, false)) {
                    show_toast(now_us, "NEXT CLIP", prism_player_current_name());
                }
            } else if (tev.gesture == TOUCH_GESTURE_SWIPE_RIGHT) {
                if (prism_player_prev(&s_settings, false)) {
                    show_toast(now_us, "PREV CLIP", prism_player_current_name());
                }
            } else if (tev.gesture == TOUCH_GESTURE_TAP) {
                s_hud_until_us = (now_us < s_hud_until_us) ? 0 : (now_us + HUD_SHOW_US);
            }
        }

        /* 5. Scheduled sleep & battery protection */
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
            if (s_settings.scene == LUMI_SCENE_HOLOCORE ||
                s_settings.scene == LUMI_SCENE_JELLYFISH ||
                s_settings.scene == LUMI_SCENE_FLAME) {
                audio_mic_state_t mic_wake;
                audio_mic_get_state(&mic_wake);
                if (mic_wake.peak_pulse > 0.85f) {
                    display_co5300_wake();
                    s_manual_wake = true;
                    s_fade_start_us = now_us;
                    holocore_trigger_ripple(&s_holocore, 0);
                    continue;
                }
            }
            vTaskDelay(pdMS_TO_TICKS(50));
            next_frame_us = esp_timer_get_time();
            last_frame_us = next_frame_us;
            continue;
        }

        /* 6. Render frame */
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
                    .tap_trigger = tap_now || (mic.peak_pulse > 0.80f),
                    .chem_id     = s_settings.theme_id,
                };
                flame_step_and_render(s_flame, fb, dt_sec, t_sec, &fin);
                period_us = 50000; /* 20 fps */
            } else if (s_settings.scene == LUMI_SCENE_HOLOCORE) {
                audio_mic_state_t mic;
                audio_mic_get_state(&mic);
                float ix = 0.0f, iy = 0.0f, iz = 0.0f;
                imu_qmi8658_get_motion(&ix, &iy, &iz);
                bool sig_on = (now_us < s_sig_until_us);
                holocore_input_t hin = {
                    .mic_energy    = mic.energy,
                    .mic_bass      = mic.bass,
                    .mic_pan       = mic.pan,
                    .mic_pulse     = mic.peak_pulse,
                    .imu_ax        = ix,
                    .imu_ay        = iy,
                    .imu_az        = iz,
                    .theme_id      = s_settings.theme_id,
                    .rtc           = &rtc,
                    .signal_active = sig_on,
                    .signal_color  = s_sig_color,
                    .signal_label  = sig_on ? s_sig_label : NULL,
                };
                holocore_step_and_render(&s_holocore, fb, dt_sec, t_sec, &hin);
                period_us = 40000; /* 25 fps */
            } else if (s_settings.scene == LUMI_SCENE_CLOCK) {
                gfx_render_clock(fb, t_sec, &rtc, &bat, s_settings.theme_id);
                period_us = 50000; /* 20 fps */
            } else if (s_settings.scene == LUMI_SCENE_MEMO) {
                gfx_render_memo(fb, t_sec, s_settings.memo_title, s_settings.memo_sub, s_settings.theme_id);
                period_us = 40000; /* 25 fps */
            } else if (s_settings.scene == LUMI_SCENE_AMBIENT) {
                gfx_render_ambient(fb, t_sec, s_settings.ambient_style, s_settings.theme_id);
                period_us = 40000; /* 25 fps */
            } else if (!prism_player_step(fb, now_us, &s_settings, &period_us)) {
                /* No clips loaded: render built-in procedural holographic standby animation */
                gfx_render_standby(fb, t_sec, wst.active, wst.ap_mode, wst.ssid, wst.ip);
                period_us = 40000; /* 25 fps smooth vector standby */
            }

            /* Smooth 260ms optical fade-in after switching exhibits */
            int64_t fade_dt = now_us - s_fade_start_us;
            if (fade_dt >= 0 && fade_dt < 260000LL) {
                uint8_t ffac = (uint8_t)((fade_dt * 255LL) / 260000LL);
                gfx_scale_brightness(fb, ffac);
            }

            /* Overlays: On-device zero-web UI takes priority */
            if (ondevice_ui_is_open(&s_ui)) {
                ondevice_ui_render(fb, &s_ui, &s_settings, wst.active);
            } else if (now_us < s_wifi_card_until_us && wst.active) {
                gfx_render_wifi_card(fb, wst.ap_mode, wst.ssid, wst.ip);
            } else if (now_us < s_hud_until_us) {
                hud_info_t hi = {
                    .bat           = bat,
                    .rtc           = rtc,
                    .prism_mode    = s_settings.prism_mode,
                    .brightness    = s_settings.brightness,
                    .clip_name     = prism_player_current_name(),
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
