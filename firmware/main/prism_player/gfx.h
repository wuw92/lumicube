#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "board_pins.h"
#include "pmu_axp2101.h"
#include "rtc_pcf85063.h"

static inline uint16_t gfx_rgb565(uint8_t r, uint8_t g, uint8_t b) {
    return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

typedef struct {
    battery_status_t bat;
    rtc_time_t rtc;
    prism_mode_t prism_mode;
    uint8_t brightness;
    const char *clip_name;
    int clip_index;
    int clip_count;
    bool wifi_on;
    bool wifi_ap_mode;
    const char *wifi_ssid;
    const char *wifi_ip;
    bool sleep_enabled;
    uint8_t sleep_start;
    uint8_t sleep_end;
} hud_info_t;

void gfx_clear(uint16_t *fb);
void gfx_scale_brightness(uint16_t *fb, uint8_t factor_0_255);
void gfx_blend_px(uint16_t *fb, int x, int y, uint16_t color, uint8_t alpha);
void gfx_add_px(uint16_t *fb, int x, int y, uint8_t r, uint8_t g, uint8_t b);
void gfx_add_circle_aa(uint16_t *fb, float cx, float cy, float r, uint8_t cr, uint8_t cg, uint8_t cb, float intensity);
void gfx_add_line_aa(uint16_t *fb, float x0, float y0, float x1, float y1, float half_w,
                     uint8_t cr, uint8_t cg, uint8_t cb, float intensity);
void gfx_fill_circle_aa(uint16_t *fb, float cx, float cy, float r, uint16_t color, uint8_t alpha);
void gfx_fill_round_rect_aa(uint16_t *fb, float x, float y, float w, float h, float r, uint16_t color, uint8_t alpha);
void gfx_draw_line_aa(uint16_t *fb, float x0, float y0, float x1, float y1, float half_w, uint16_t color, uint8_t alpha);

int  gfx_text_width_5x7(const char *str, int scale);
void gfx_draw_text_5x7(uint16_t *fb, int x, int y, const char *str, int scale, uint16_t color, uint8_t alpha);
void gfx_draw_text_centered(uint16_t *fb, int cx, int y, const char *str, int scale, uint16_t color, uint8_t alpha);

/* Anti-aliased geometric vector stroke font (zero blocky pixels) */
float gfx_text_width_smooth(const char *str, float height);
void  gfx_draw_text_smooth(uint16_t *fb, float x, float y, const char *str,
                           float height, float stroke_w, uint16_t color, uint8_t alpha);
void  gfx_draw_text_smooth_centered(uint16_t *fb, float cx, float y, const char *str,
                                    float height, float stroke_w, uint16_t color, uint8_t alpha);

/* Built-in procedural holographic prism standby animation (pure black background) */
void gfx_render_standby(uint16_t *fb, float t_sec, bool wifi_on, bool wifi_ap,
                        const char *wifi_ssid, const char *wifi_ip);

/* V2: Holographic floating clock (pure black background) */
void gfx_render_clock(uint16_t *fb, float t_sec, const rtc_time_t *rtc,
                      const battery_status_t *bat, uint8_t theme_id);

/* V2: Holographic neon message board / desk status sign (pure black background) */
void gfx_render_memo(uint16_t *fb, float t_sec, const char *title,
                     const char *sub, uint8_t theme_id);

/* V3: Real-time procedural holographic ambient (0=Aurora, 1=Starfield, 2=Vinyl) */
void gfx_render_ambient(uint16_t *fb, float t_sec, uint8_t style, uint8_t theme_id);

/* Semi-transparent HUD overlay (PWR short press / Direct tap) */
void gfx_render_hud(uint16_t *fb, const hud_info_t *info);

/* Brief centered toast pill (mode / brightness / clip feedback) */
void gfx_render_toast(uint16_t *fb, const char *line1, const char *line2);

/* Wi-Fi management info banner */
void gfx_render_wifi_card(uint16_t *fb, bool ap_mode, const char *ssid, const char *ip);

/* Low battery warning badge */
void gfx_render_low_battery(uint16_t *fb, uint8_t percent);

/* Shutdown screen */
void gfx_render_shutdown(uint16_t *fb);
