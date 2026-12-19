#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "settings_nvs.h"

#define STORAGE_MAX_CLIPS   64
#define STORAGE_MAX_PATH    160

typedef struct {
    bool mounted;
    bool is_sd;
    uint64_t total_bytes;
    uint64_t free_bytes;
    uint64_t used_bytes;
} storage_stats_t;

typedef struct {
    char name[LUMI_MAX_CLIP_NAME];
    char title[64];
    uint32_t size_bytes;
    uint16_t width;
    uint16_t height;
    uint8_t fps;
    uint32_t frame_count;
} storage_clip_info_t;

bool storage_mgr_init(void);
storage_stats_t storage_mgr_get_stats(void);
const char *storage_mgr_mount_point(void);
bool storage_mgr_is_sd(void);

/* Build full VFS path for a clip name; returns false if name is invalid */
bool storage_mgr_build_path(const char *clip_name, char *out_path, size_t out_size);
bool storage_mgr_is_valid_name(const char *clip_name);

/* Enumerate valid .prism clips sorted by name */
int storage_mgr_list_clips(storage_clip_info_t *out_list, int max_count);

/* File management */
bool storage_mgr_delete_clip(const char *clip_name);
bool storage_mgr_rename_clip(const char *old_name, const char *new_name);

/* Validate an already-written file as .prism v1 and atomically move into place */
bool storage_mgr_commit_upload(const char *tmp_path, const char *dest_name, char *err_buf, size_t err_size);

/* Lock/unlock around file access when needed */
void storage_mgr_lock(void);
void storage_mgr_unlock(void);
