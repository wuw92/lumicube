#include "prism_player.h"
#include "prism_format.h"
#include "gfx.h"
#include "board_pins.h"
#include "esp_jpeg_dec.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>

static const char *TAG = "prism_player";

#define MAX_JPEG_FRAME_BYTES  (192 * 1024)
#define FB_BYTES              ((size_t)PANEL_WIDTH * PANEL_HEIGHT * sizeof(uint16_t))
#define FADE_IN_FRAMES        4

static storage_clip_info_t s_clips[STORAGE_MAX_CLIPS];
static int s_clip_count = 0;
static int s_current_idx = -1;
static char s_current_name[LUMI_MAX_CLIP_NAME];

static FILE *s_file = NULL;
static prism_header_t s_hdr;
static prism_index_entry_t *s_index = NULL;
static uint32_t s_cur_frame = 0;
static int64_t s_clip_started_us = 0;
static int s_fade_frame = 0;

static uint8_t *s_jpeg_buf = NULL;
static uint16_t *s_decode_buf = NULL; /* 16-byte aligned PSRAM decode buffer */
static jpeg_dec_handle_t s_jdec = NULL;

bool prism_player_init(void) {
    s_jpeg_buf = heap_caps_aligned_alloc(16, MAX_JPEG_FRAME_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s_decode_buf = heap_caps_aligned_alloc(16, FB_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_jpeg_buf || !s_decode_buf) {
        ESP_LOGE(TAG, "PSRAM buffer alloc failed");
        return false;
    }

    jpeg_dec_config_t cfg = DEFAULT_JPEG_DEC_CONFIG();
    cfg.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;
    if (jpeg_dec_open(&cfg, &s_jdec) != JPEG_ERR_OK || !s_jdec) {
        ESP_LOGE(TAG, "esp_new_jpeg open failed");
        return false;
    }

    ESP_LOGI(TAG, "prism_player ready (PSRAM buffers + esp_new_jpeg)");
    return true;
}

void prism_player_close_active(void) {
    if (s_file) {
        fclose(s_file);
        s_file = NULL;
    }
    if (s_index) {
        free(s_index);
        s_index = NULL;
    }
    s_cur_frame = 0;
}

static bool open_clip_index(int idx, int64_t now_us) {
    prism_player_close_active();
    if (idx < 0 || idx >= s_clip_count) {
        s_current_idx = -1;
        s_current_name[0] = '\0';
        return false;
    }

    char path[STORAGE_MAX_PATH];
    if (!storage_mgr_build_path(s_clips[idx].name, path, sizeof(path))) {
        return false;
    }

    storage_mgr_lock();
    FILE *f = fopen(path, "rb");
    if (!f) {
        storage_mgr_unlock();
        ESP_LOGW(TAG, "failed to open %s", path);
        return false;
    }

    prism_header_t hdr;
    if (fread(&hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
        !prism_header_valid(&hdr, s_clips[idx].size_bytes)) {
        fclose(f);
        storage_mgr_unlock();
        ESP_LOGW(TAG, "invalid header in %s", path);
        return false;
    }

    size_t idx_bytes = (size_t)hdr.frame_count * sizeof(prism_index_entry_t);
    prism_index_entry_t *index = heap_caps_malloc(idx_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!index) {
        fclose(f);
        storage_mgr_unlock();
        ESP_LOGE(TAG, "OOM for index (%u frames)", (unsigned)hdr.frame_count);
        return false;
    }

    if (fseek(f, (long)hdr.index_offset, SEEK_SET) != 0 ||
        fread(index, 1, idx_bytes, f) != idx_bytes) {
        free(index);
        fclose(f);
        storage_mgr_unlock();
        ESP_LOGW(TAG, "failed to read index in %s", path);
        return false;
    }
    storage_mgr_unlock();

    s_file = f;
    s_hdr = hdr;
    s_index = index;
    s_current_idx = idx;
    strncpy(s_current_name, s_clips[idx].name, sizeof(s_current_name) - 1);
    s_current_name[sizeof(s_current_name) - 1] = '\0';

    s_cur_frame = (hdr.loop_start < hdr.frame_count) ? hdr.loop_start : 0;
    s_clip_started_us = now_us;
    s_fade_frame = 0;

    settings_nvs_save_last_clip(s_current_name);
    ESP_LOGI(TAG, "playing [%d/%d] %s (%ux%u @ %ufps, %lu frames)",
             idx + 1, s_clip_count, s_current_name,
             hdr.width, hdr.height, hdr.fps, (unsigned long)hdr.frame_count);
    return true;
}

void prism_player_reload_playlist(const lumi_settings_t *settings) {
    char want_name[LUMI_MAX_CLIP_NAME];
    if (s_current_name[0]) {
        strncpy(want_name, s_current_name, sizeof(want_name) - 1);
        want_name[sizeof(want_name) - 1] = '\0';
    } else if (settings && settings->last_clip[0]) {
        strncpy(want_name, settings->last_clip, sizeof(want_name) - 1);
        want_name[sizeof(want_name) - 1] = '\0';
    } else {
        want_name[0] = '\0';
    }

    prism_player_close_active();
    s_clip_count = storage_mgr_list_clips(s_clips, STORAGE_MAX_CLIPS);
    s_current_idx = -1;

    if (s_clip_count == 0) {
        s_current_name[0] = '\0';
        return;
    }

    int target = 0;
    if (want_name[0]) {
        for (int i = 0; i < s_clip_count; i++) {
            if (strcmp(s_clips[i].name, want_name) == 0) {
                target = i;
                break;
            }
        }
    }
    open_clip_index(target, 0);
}

bool prism_player_play_by_name(const char *clip_name, const lumi_settings_t *settings) {
    (void)settings;
    if (!clip_name || !clip_name[0]) return false;
    for (int i = 0; i < s_clip_count; i++) {
        if (strcmp(s_clips[i].name, clip_name) == 0) {
            return open_clip_index(i, 0);
        }
    }
    return false;
}

static bool step_clip(int dir, const lumi_settings_t *settings, bool respect_disabled) {
    if (s_clip_count <= 0) return false;
    if (s_clip_count == 1) {
        return s_file ? true : open_clip_index(0, 0);
    }

    int start = (s_current_idx >= 0) ? s_current_idx : 0;
    for (int step = 1; step <= s_clip_count; step++) {
        int cand = (start + dir * step + s_clip_count * 4) % s_clip_count;
        if (!respect_disabled || !settings || !settings_is_clip_disabled(settings, s_clips[cand].name)) {
            if (cand == s_current_idx && s_file) return true;
            return open_clip_index(cand, 0);
        }
    }
    return false;
}

bool prism_player_next(const lumi_settings_t *settings, bool respect_disabled) {
    return step_clip(+1, settings, respect_disabled);
}

bool prism_player_prev(const lumi_settings_t *settings, bool respect_disabled) {
    return step_clip(-1, settings, respect_disabled);
}

bool prism_player_step(uint16_t *out_fb, int64_t now_us, const lumi_settings_t *settings, int64_t *frame_period_us) {
    if (frame_period_us) *frame_period_us = 55555; /* default ~18fps */
    if (!s_file || !s_index || !s_jdec || !out_fb) return false;

    if (s_clip_started_us == 0) {
        s_clip_started_us = now_us;
    }

    /* Auto carousel check */
    if (settings && settings->carousel_enabled && s_clip_count > 1) {
        int64_t interval_us = (int64_t)settings->carousel_interval_s * 1000000LL;
        if (now_us - s_clip_started_us >= interval_us) {
            prism_player_next(settings, true);
            s_clip_started_us = now_us;
            if (!s_file || !s_index) return false;
        }
    }

    uint32_t loop_start = (s_hdr.loop_start < s_hdr.frame_count) ? s_hdr.loop_start : 0;
    uint32_t loop_end   = (s_hdr.loop_end > loop_start && s_hdr.loop_end <= s_hdr.frame_count)
                            ? s_hdr.loop_end : s_hdr.frame_count;

    if (s_cur_frame >= loop_end) {
        s_cur_frame = loop_start;
    }

    prism_index_entry_t ent = s_index[s_cur_frame];
    s_cur_frame++;
    if (s_cur_frame >= loop_end) s_cur_frame = loop_start;

    if (frame_period_us && s_hdr.fps > 0) {
        *frame_period_us = 1000000LL / (int64_t)s_hdr.fps;
    }

    if (ent.size == 0 || ent.size > MAX_JPEG_FRAME_BYTES) {
        ESP_LOGW(TAG, "skip oversized frame (%lu B)", (unsigned long)ent.size);
        return true;
    }

    storage_mgr_lock();
    bool read_ok = (fseek(s_file, (long)ent.offset, SEEK_SET) == 0) &&
                   (fread(s_jpeg_buf, 1, ent.size, s_file) == ent.size);
    storage_mgr_unlock();

    if (!read_ok) {
        ESP_LOGW(TAG, "frame read error");
        return true;
    }

    jpeg_dec_io_t io = {
        .inbuf = s_jpeg_buf,
        .inbuf_len = (int)ent.size,
        .outbuf = (uint8_t *)s_decode_buf,
    };
    jpeg_dec_header_info_t info;
    memset(&info, 0, sizeof(info));

    jpeg_error_t ret = jpeg_dec_parse_header(s_jdec, &io, &info);
    if (ret != JPEG_ERR_OK || info.width <= 0 || info.height <= 0 ||
        info.width > PANEL_WIDTH || info.height > PANEL_HEIGHT) {
        ESP_LOGW(TAG, "jpeg header err=%d (%dx%d)", (int)ret, info.width, info.height);
        return true;
    }

    ret = jpeg_dec_process(s_jdec, &io);
    if (ret != JPEG_ERR_OK) {
        ESP_LOGW(TAG, "jpeg decode err=%d", (int)ret);
        return true;
    }

    if (info.width == PANEL_WIDTH && info.height == PANEL_HEIGHT) {
        memcpy(out_fb, s_decode_buf, FB_BYTES);
    } else {
        /* Center smaller clips on pure black */
        gfx_clear(out_fb);
        int ox = (PANEL_WIDTH - info.width) / 2;
        int oy = (PANEL_HEIGHT - info.height) / 2;
        for (int y = 0; y < info.height; y++) {
            memcpy(out_fb + (size_t)(oy + y) * PANEL_WIDTH + ox,
                   s_decode_buf + (size_t)y * info.width,
                   (size_t)info.width * sizeof(uint16_t));
        }
    }

    if (s_fade_frame < FADE_IN_FRAMES) {
        s_fade_frame++;
        uint8_t factor = (uint8_t)((s_fade_frame * 255) / FADE_IN_FRAMES);
        gfx_scale_brightness(out_fb, factor);
    }

    return true;
}

bool prism_player_has_clip(void) {
    return s_file != NULL && s_clip_count > 0;
}

const char *prism_player_current_name(void) {
    return s_current_name;
}

int prism_player_current_index(void) {
    return s_current_idx;
}

int prism_player_clip_count(void) {
    return s_clip_count;
}
