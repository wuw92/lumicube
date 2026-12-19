#include "storage_mgr.h"
#include "board_pins.h"
#include "prism_format.h"
#include "esp_vfs_fat.h"
#include "sdmmc_cmd.h"
#include "driver/sdmmc_host.h"
#include "wear_levelling.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *TAG = "storage_mgr";

#define MOUNT_SD       "/sdcard"
#define MOUNT_INTERNAL "/storage"

static bool s_mounted = false;
static bool s_is_sd = false;
static const char *s_mount_point = MOUNT_INTERNAL;
static wl_handle_t s_wl_handle = WL_INVALID_HANDLE;
static sdmmc_card_t *s_sd_card = NULL;
static SemaphoreHandle_t s_mutex = NULL;

void storage_mgr_lock(void) {
    if (s_mutex) xSemaphoreTakeRecursive(s_mutex, portMAX_DELAY);
}

void storage_mgr_unlock(void) {
    if (s_mutex) xSemaphoreGiveRecursive(s_mutex);
}

static bool try_mount_sd(void) {
    esp_vfs_fat_sdmmc_mount_config_t mount_cfg = {
        .format_if_mount_failed = false,
        .max_files = 6,
        .allocation_unit_size = 16 * 1024,
    };

    sdmmc_host_t host = SDMMC_HOST_DEFAULT();
    host.max_freq_khz = SDMMC_FREQ_DEFAULT;

    sdmmc_slot_config_t slot_cfg = SDMMC_SLOT_CONFIG_DEFAULT();
    slot_cfg.width = 1;
    slot_cfg.clk = PIN_SD_CLK;
    slot_cfg.cmd = PIN_SD_CMD;
    slot_cfg.d0  = PIN_SD_D0;
    slot_cfg.flags |= SDMMC_SLOT_FLAG_INTERNAL_PULLUP;

    esp_err_t ret = esp_vfs_fat_sdmmc_mount(MOUNT_SD, &host, &slot_cfg, &mount_cfg, &s_sd_card);
    if (ret == ESP_OK) {
        ESP_LOGI(TAG, "microSD mounted at %s", MOUNT_SD);
        return true;
    }
    ESP_LOGI(TAG, "no microSD detected (%s), using internal flash storage", esp_err_to_name(ret));
    return false;
}

static bool mount_internal_fat(void) {
    const esp_vfs_fat_mount_config_t mount_cfg = {
        .format_if_mount_failed = true,
        .max_files = 6,
        .allocation_unit_size = 4096,
    };
    esp_err_t ret = esp_vfs_fat_spiflash_mount_rw_wl(MOUNT_INTERNAL, "storage", &mount_cfg, &s_wl_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "internal FATFS mount failed: %s", esp_err_to_name(ret));
        return false;
    }
    ESP_LOGI(TAG, "internal FATFS mounted at %s", MOUNT_INTERNAL);
    return true;
}

bool storage_mgr_init(void) {
    if (!s_mutex) {
        s_mutex = xSemaphoreCreateRecursiveMutex();
    }

    if (try_mount_sd()) {
        s_mounted = true;
        s_is_sd = true;
        s_mount_point = MOUNT_SD;
    } else if (mount_internal_fat()) {
        s_mounted = true;
        s_is_sd = false;
        s_mount_point = MOUNT_INTERNAL;
    } else {
        s_mounted = false;
        return false;
    }

    storage_stats_t st = storage_mgr_get_stats();
    ESP_LOGI(TAG, "storage ready (%s): %.2f MB free / %.2f MB total",
             s_is_sd ? "microSD" : "internal",
             (double)st.free_bytes / (1024.0 * 1024.0),
             (double)st.total_bytes / (1024.0 * 1024.0));
    return true;
}

storage_stats_t storage_mgr_get_stats(void) {
    storage_stats_t st = {
        .mounted = s_mounted,
        .is_sd = s_is_sd,
    };
    if (!s_mounted) return st;

    uint64_t total = 0, free_b = 0;
    if (esp_vfs_fat_info(s_mount_point, &total, &free_b) == ESP_OK) {
        st.total_bytes = total;
        st.free_bytes = free_b;
        st.used_bytes = (total >= free_b) ? (total - free_b) : 0;
    }
    return st;
}

const char *storage_mgr_mount_point(void) {
    return s_mount_point;
}

bool storage_mgr_is_sd(void) {
    return s_is_sd;
}

static bool has_prism_ext(const char *name) {
    size_t len = strlen(name);
    if (len < 7) return false; /* at least "a.prism" */
    return strcasecmp(name + len - 6, ".prism") == 0;
}

bool storage_mgr_is_valid_name(const char *clip_name) {
    if (!clip_name || !clip_name[0]) return false;
    size_t len = strlen(clip_name);
    if (len >= LUMI_MAX_CLIP_NAME || !has_prism_ext(clip_name)) return false;
    if (clip_name[0] == '.') return false;
    for (size_t i = 0; i < len; i++) {
        char c = clip_name[i];
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' ||
            c == '"' || c == '<' || c == '>' || c == '|' || (unsigned char)c < 0x20) {
            return false;
        }
    }
    if (strstr(clip_name, "..") != NULL) return false;
    return true;
}

bool storage_mgr_build_path(const char *clip_name, char *out_path, size_t out_size) {
    if (!s_mounted || !storage_mgr_is_valid_name(clip_name) || !out_path) return false;
    int n = snprintf(out_path, out_size, "%s/%s", s_mount_point, clip_name);
    return n > 0 && (size_t)n < out_size;
}

static int cmp_clip_info(const void *a, const void *b) {
    const storage_clip_info_t *ca = (const storage_clip_info_t *)a;
    const storage_clip_info_t *cb = (const storage_clip_info_t *)b;
    return strcasecmp(ca->name, cb->name);
}

static bool inspect_prism_file(const char *path, storage_clip_info_t *info) {
    struct stat st;
    if (stat(path, &st) != 0 || st.st_size < PRISM_HEADER_SIZE) return false;

    FILE *f = fopen(path, "rb");
    if (!f) return false;

    prism_header_t hdr;
    bool ok = (fread(&hdr, 1, sizeof(hdr), f) == sizeof(hdr)) &&
              prism_header_valid(&hdr, (uint32_t)st.st_size);
    if (ok) {
        info->size_bytes  = (uint32_t)st.st_size;
        info->width       = hdr.width;
        info->height      = hdr.height;
        info->fps         = hdr.fps;
        info->frame_count = hdr.frame_count;
        info->title[0]    = '\0';
        if (hdr.title_len > 0) {
            size_t tlen = hdr.title_len;
            if (tlen >= sizeof(info->title)) tlen = sizeof(info->title) - 1;
            if (fread(info->title, 1, tlen, f) == tlen) {
                info->title[tlen] = '\0';
            }
        }
    }
    fclose(f);
    return ok;
}

int storage_mgr_list_clips(storage_clip_info_t *out_list, int max_count) {
    if (!s_mounted || !out_list || max_count <= 0) return 0;

    if (s_mutex) xSemaphoreTakeRecursive(s_mutex, portMAX_DELAY);
    int count = 0;
    DIR *dir = opendir(s_mount_point);
    if (dir) {
        struct dirent *ent;
        while ((ent = readdir(dir)) != NULL && count < max_count) {
            if (!storage_mgr_is_valid_name(ent->d_name)) continue;
            char full[STORAGE_MAX_PATH];
            if (!storage_mgr_build_path(ent->d_name, full, sizeof(full))) continue;

            storage_clip_info_t info;
            memset(&info, 0, sizeof(info));
            strncpy(info.name, ent->d_name, sizeof(info.name) - 1);
            if (inspect_prism_file(full, &info)) {
                out_list[count++] = info;
            }
        }
        closedir(dir);
    }
    if (count > 1) {
        qsort(out_list, (size_t)count, sizeof(storage_clip_info_t), cmp_clip_info);
    }
    if (s_mutex) xSemaphoreGiveRecursive(s_mutex);
    return count;
}

bool storage_mgr_delete_clip(const char *clip_name) {
    char path[STORAGE_MAX_PATH];
    if (!storage_mgr_build_path(clip_name, path, sizeof(path))) return false;
    if (s_mutex) xSemaphoreTakeRecursive(s_mutex, portMAX_DELAY);
    bool ok = (unlink(path) == 0);
    if (s_mutex) xSemaphoreGiveRecursive(s_mutex);
    return ok;
}

bool storage_mgr_rename_clip(const char *old_name, const char *new_name) {
    char old_path[STORAGE_MAX_PATH];
    char new_path[STORAGE_MAX_PATH];
    if (!storage_mgr_build_path(old_name, old_path, sizeof(old_path)) ||
        !storage_mgr_build_path(new_name, new_path, sizeof(new_path))) {
        return false;
    }
    if (s_mutex) xSemaphoreTakeRecursive(s_mutex, portMAX_DELAY);
    bool ok = (rename(old_path, new_path) == 0);
    if (s_mutex) xSemaphoreGiveRecursive(s_mutex);
    return ok;
}

bool storage_mgr_commit_upload(const char *tmp_path, const char *dest_name, char *err_buf, size_t err_size) {
    char dest_path[STORAGE_MAX_PATH];
    if (!storage_mgr_build_path(dest_name, dest_path, sizeof(dest_path))) {
        if (err_buf) snprintf(err_buf, err_size, "invalid filename (must end with .prism)");
        unlink(tmp_path);
        return false;
    }

    storage_clip_info_t check;
    memset(&check, 0, sizeof(check));
    if (!inspect_prism_file(tmp_path, &check)) {
        if (err_buf) snprintf(err_buf, err_size, "invalid .prism v1 file header or truncated data");
        unlink(tmp_path);
        return false;
    }

    if (s_mutex) xSemaphoreTakeRecursive(s_mutex, portMAX_DELAY);
    unlink(dest_path); /* overwrite if already exists */
    bool ok = (rename(tmp_path, dest_path) == 0);
    if (s_mutex) xSemaphoreGiveRecursive(s_mutex);

    if (!ok) {
        if (err_buf) snprintf(err_buf, err_size, "failed to save file");
        unlink(tmp_path);
        return false;
    }
    ESP_LOGI(TAG, "saved %s (%lu B, %ux%u @ %ufps, %lu frames)",
             dest_name, (unsigned long)check.size_bytes, check.width, check.height,
             check.fps, (unsigned long)check.frame_count);
    return true;
}
