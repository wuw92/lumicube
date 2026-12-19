#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "settings_nvs.h"
#include "storage_mgr.h"

/*
 * Decoupled Prism Player engine.
 * Decodes .prism v1 MJPEG clips into PSRAM double buffers using esp_new_jpeg.
 */

bool prism_player_init(void);

/* Refresh playlist from storage_mgr and keep or restore current clip */
void prism_player_reload_playlist(const lumi_settings_t *settings);

/* Switch clips */
bool prism_player_play_by_name(const char *clip_name, const lumi_settings_t *settings);
bool prism_player_next(const lumi_settings_t *settings, bool respect_disabled);
bool prism_player_prev(const lumi_settings_t *settings, bool respect_disabled);

/* Close active file handle (e.g., before deleting/overwriting current clip) */
void prism_player_close_active(void);

/*
 * Decode next frame into out_fb (480x480 RGB565 LE).
 * Returns true if a .prism frame was decoded; false if no clip is loaded (caller renders standby).
 * Outputs target frame period in microseconds via *frame_period_us.
 */
bool prism_player_step(uint16_t *out_fb, int64_t now_us, const lumi_settings_t *settings, int64_t *frame_period_us);

/* Query state */
bool prism_player_has_clip(void);
const char *prism_player_current_name(void);
int prism_player_current_index(void);
int prism_player_clip_count(void);
