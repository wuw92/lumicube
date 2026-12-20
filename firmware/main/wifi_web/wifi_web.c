#include "wifi_web.h"
#include "web_ui_gz.h"
#include "storage_mgr.h"
#include "rtc_pcf85063.h"

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_http_server.h"
#include "esp_mac.h"
#include "esp_log.h"
#include "esp_sntp.h"
#include "mdns.h"
#include "cJSON.h"
#include "lwip/sockets.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *TAG = "wifi_web";

#define BIT_STA_GOT_IP   BIT0
#define BIT_STA_FAIL     BIT1
#define MAX_STA_RETRIES  4

static lumi_settings_t *s_cfg = NULL;
static wifi_web_hooks_t s_hooks;

static bool s_inited = false;
static bool s_active = false;
static bool s_ap_mode = false;
static bool s_sta_connected = false;
static char s_ssid[LUMI_MAX_SSID];
static char s_ip[20];

static esp_netif_t *s_netif_sta = NULL;
static esp_netif_t *s_netif_ap = NULL;
static httpd_handle_t s_httpd = NULL;
static EventGroupHandle_t s_wifi_eg = NULL;
static int s_sta_retries = 0;

static volatile bool s_dns_run = false;
static TaskHandle_t s_dns_task = NULL;
static bool s_mdns_started = false;
static bool s_sntp_started = false;

/* ===== Helpers ===== */

static void url_decode(const char *src, char *dst, size_t dst_size) {
    size_t di = 0;
    for (size_t si = 0; src[si] && di + 1 < dst_size; si++) {
        if (src[si] == '%' && isxdigit((unsigned char)src[si + 1]) && isxdigit((unsigned char)src[si + 2])) {
            char hex[3] = { src[si + 1], src[si + 2], 0 };
            dst[di++] = (char)strtol(hex, NULL, 16);
            si += 2;
        } else if (src[si] == '+') {
            dst[di++] = ' ';
        } else {
            dst[di++] = src[si];
        }
    }
    dst[di] = '\0';
}

static esp_err_t send_json(httpd_req_t *req, int status_code, cJSON *root) {
    char *str = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!str) return httpd_resp_send_500(req);

    if (status_code == 400) httpd_resp_set_status(req, "400 Bad Request");
    else if (status_code == 404) httpd_resp_set_status(req, "404 Not Found");
    else if (status_code == 507) httpd_resp_set_status(req, "507 Insufficient Storage");

    httpd_resp_set_type(req, "application/json; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-store");
    esp_err_t r = httpd_resp_sendstr(req, str);
    free(str);
    return r;
}

static esp_err_t send_ok(httpd_req_t *req) {
    cJSON *j = cJSON_CreateObject();
    cJSON_AddBoolToObject(j, "ok", true);
    return send_json(req, 200, j);
}

static esp_err_t send_err(httpd_req_t *req, int code, const char *msg) {
    cJSON *j = cJSON_CreateObject();
    cJSON_AddBoolToObject(j, "ok", false);
    cJSON_AddStringToObject(j, "error", msg ? msg : "error");
    return send_json(req, code, j);
}

static cJSON *read_json_body(httpd_req_t *req) {
    if (req->content_len <= 0 || req->content_len > 4096) return NULL;
    char *buf = malloc((size_t)req->content_len + 1);
    if (!buf) return NULL;
    int got = 0;
    while (got < req->content_len) {
        int r = httpd_req_recv(req, buf + got, req->content_len - got);
        if (r <= 0) {
            if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
            free(buf);
            return NULL;
        }
        got += r;
    }
    buf[got] = '\0';
    cJSON *root = cJSON_Parse(buf);
    free(buf);
    return root;
}

/* ===== Captive Portal DNS responder (AP mode only) ===== */

static void dns_task_fn(void *arg) {
    (void)arg;
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        s_dns_task = NULL;
        vTaskDelete(NULL);
        return;
    }

    struct timeval tv = { .tv_sec = 0, .tv_usec = 300000 };
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(53),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
        close(sock);
        s_dns_task = NULL;
        vTaskDelete(NULL);
        return;
    }

    uint8_t pkt[256];
    while (s_dns_run) {
        struct sockaddr_in from;
        socklen_t flen = sizeof(from);
        int len = recvfrom(sock, pkt, sizeof(pkt) - 16, 0, (struct sockaddr *)&from, &flen);
        if (len < 12) continue;

        /* Build minimal DNS A-record response pointing to 192.168.4.1 */
        pkt[2] = 0x81; pkt[3] = 0x80; /* QR=1, AA=0, RD=1, RA=1 */
        pkt[6] = 0x00; pkt[7] = 0x01; /* ANCOUNT=1 */
        pkt[8] = 0x00; pkt[9] = 0x00;
        pkt[10] = 0x00; pkt[11] = 0x00;

        static const uint8_t ans[16] = {
            0xC0, 0x0C,             /* pointer to query name */
            0x00, 0x01, 0x00, 0x01, /* TYPE=A, CLASS=IN */
            0x00, 0x00, 0x00, 0x3C, /* TTL=60s */
            0x00, 0x04,             /* RDLENGTH=4 */
            192, 168, 4, 1          /* 192.168.4.1 */
        };
        if (len + (int)sizeof(ans) <= (int)sizeof(pkt)) {
            memcpy(pkt + len, ans, sizeof(ans));
            sendto(sock, pkt, len + (int)sizeof(ans), 0, (struct sockaddr *)&from, flen);
        }
    }

    close(sock);
    s_dns_task = NULL;
    vTaskDelete(NULL);
}

/* ===== SNTP -> PCF85063 RTC sync ===== */

static void on_sntp_sync(struct timeval *tv) {
    if (!tv || !s_cfg) return;
    time_t local_sec = tv->tv_sec + (time_t)s_cfg->tz_offset_h * 3600;
    struct tm tm_info;
    gmtime_r(&local_sec, &tm_info);
    rtc_pcf85063_set_time(tm_info.tm_year + 1900, tm_info.tm_mon + 1, tm_info.tm_mday,
                          tm_info.tm_hour, tm_info.tm_min, tm_info.tm_sec);
    ESP_LOGI(TAG, "NTP synced RTC -> %04d-%02d-%02d %02d:%02d:%02d (UTC%+d)",
             tm_info.tm_year + 1900, tm_info.tm_mon + 1, tm_info.tm_mday,
             tm_info.tm_hour, tm_info.tm_min, tm_info.tm_sec, (int)s_cfg->tz_offset_h);
}

static void start_sntp(void) {
    if (s_sntp_started) return;
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "ntp.aliyun.com");
    esp_sntp_setservername(1, "pool.ntp.org");
    esp_sntp_set_time_sync_notification_cb(on_sntp_sync);
    esp_sntp_init();
    s_sntp_started = true;
}

static void stop_sntp(void) {
    if (!s_sntp_started) return;
    esp_sntp_stop();
    s_sntp_started = false;
}

/* ===== HTTP Handlers ===== */

static esp_err_t h_index(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Content-Encoding", "gzip");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, (const char *)WEB_UI_HTML_GZ, (ssize_t)WEB_UI_HTML_GZ_LEN);
}

static esp_err_t h_captive_redirect(httpd_req_t *req) {
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://192.168.4.1/");
    return httpd_resp_send(req, NULL, 0);
}

static esp_err_t h_api_status(httpd_req_t *req) {
    storage_stats_t st = storage_mgr_get_stats();
    wifi_runtime_info_t rt;
    memset(&rt, 0, sizeof(rt));
    if (s_hooks.get_runtime_info) s_hooks.get_runtime_info(&rt);

    cJSON *j = cJSON_CreateObject();
    cJSON_AddBoolToObject(j, "battery_valid", rt.bat.valid);
    cJSON_AddNumberToObject(j, "battery_percent", rt.bat.percent);
    cJSON_AddBoolToObject(j, "charging", rt.bat.charging);
    cJSON_AddBoolToObject(j, "vbus_good", rt.bat.vbus_good);

    char tbuf[16] = "--:--";
    if (rt.rtc.valid) snprintf(tbuf, sizeof(tbuf), "%02d:%02d", rt.rtc.hour, rt.rtc.minute);
    cJSON_AddStringToObject(j, "rtc_time", tbuf);

    cJSON_AddStringToObject(j, "current_clip", rt.current_clip);
    cJSON_AddNumberToObject(j, "prism_mode", s_cfg ? (int)s_cfg->prism_mode : 0);

    cJSON_AddBoolToObject(j, "storage_is_sd", st.is_sd);
    cJSON_AddNumberToObject(j, "storage_total", (double)st.total_bytes);
    cJSON_AddNumberToObject(j, "storage_used", (double)st.used_bytes);
    cJSON_AddNumberToObject(j, "storage_free", (double)st.free_bytes);

    cJSON_AddBoolToObject(j, "wifi_ap_mode", s_ap_mode);
    cJSON_AddStringToObject(j, "wifi_ssid", s_ssid);
    cJSON_AddStringToObject(j, "wifi_ip", s_ip);

    if (s_cfg) {
        cJSON *cfg = cJSON_AddObjectToObject(j, "settings");
        settings_nvs_to_json(s_cfg, cfg);
    }
    return send_json(req, 200, j);
}

static esp_err_t h_api_clips_list(httpd_req_t *req) {
    storage_clip_info_t *list = calloc(STORAGE_MAX_CLIPS, sizeof(storage_clip_info_t));
    if (!list) return httpd_resp_send_500(req);

    int n = storage_mgr_list_clips(list, STORAGE_MAX_CLIPS);
    cJSON *root = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(root, "clips");
    for (int i = 0; i < n; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "name", list[i].name);
        cJSON_AddStringToObject(o, "title", list[i].title);
        cJSON_AddNumberToObject(o, "size", list[i].size_bytes);
        cJSON_AddNumberToObject(o, "width", list[i].width);
        cJSON_AddNumberToObject(o, "height", list[i].height);
        cJSON_AddNumberToObject(o, "fps", list[i].fps);
        cJSON_AddNumberToObject(o, "frames", list[i].frame_count);
        cJSON_AddBoolToObject(o, "enabled", s_cfg ? !settings_is_clip_disabled(s_cfg, list[i].name) : true);
        cJSON_AddItemToArray(arr, o);
    }
    free(list);
    return send_json(req, 200, root);
}

static esp_err_t h_api_clips_play(httpd_req_t *req) {
    cJSON *j = read_json_body(req);
    if (!j) return send_err(req, 400, "invalid json");
    cJSON *n = cJSON_GetObjectItem(j, "name");
    if (!cJSON_IsString(n) || !storage_mgr_is_valid_name(n->valuestring)) {
        cJSON_Delete(j);
        return send_err(req, 400, "invalid clip name");
    }
    if (s_hooks.on_play_clip) s_hooks.on_play_clip(n->valuestring);
    cJSON_Delete(j);
    return send_ok(req);
}

static esp_err_t h_api_clips_upload(httpd_req_t *req) {
    char qbuf[256] = { 0 };
    char raw_name[128] = { 0 };
    char name[LUMI_MAX_CLIP_NAME] = { 0 };

    if (httpd_req_get_url_query_str(req, qbuf, sizeof(qbuf)) != ESP_OK ||
        httpd_query_key_value(qbuf, "name", raw_name, sizeof(raw_name)) != ESP_OK) {
        return send_err(req, 400, "missing ?name=xxx.prism");
    }
    url_decode(raw_name, name, sizeof(name));
    if (!storage_mgr_is_valid_name(name)) {
        return send_err(req, 400, "invalid filename (must end with .prism)");
    }
    if (req->content_len <= 34) {
        return send_err(req, 400, "file too small");
    }

    storage_stats_t st = storage_mgr_get_stats();
    if (!st.mounted || (uint64_t)req->content_len + 16384ULL > st.free_bytes) {
        return send_err(req, 507, "insufficient storage space");
    }

    char tmp_path[STORAGE_MAX_PATH];
    snprintf(tmp_path, sizeof(tmp_path), "%s/.upload.tmp", storage_mgr_mount_point());

    uint8_t *buf = malloc(4096);
    if (!buf) return httpd_resp_send_500(req);

    storage_mgr_lock();
    FILE *f = fopen(tmp_path, "wb");
    storage_mgr_unlock();
    if (!f) {
        free(buf);
        return send_err(req, 500, "cannot create temp file");
    }

    int remaining = req->content_len;
    bool ok = true;
    while (remaining > 0) {
        int to_read = remaining > 4096 ? 4096 : remaining;
        int r = httpd_req_recv(req, (char *)buf, to_read);
        if (r <= 0) {
            if (r == HTTPD_SOCK_ERR_TIMEOUT) continue;
            ok = false;
            break;
        }
        storage_mgr_lock();
        size_t w = fwrite(buf, 1, (size_t)r, f);
        storage_mgr_unlock();
        if (w != (size_t)r) {
            ok = false;
            break;
        }
        remaining -= r;
    }

    storage_mgr_lock();
    fclose(f);
    storage_mgr_unlock();
    free(buf);

    if (!ok) {
        unlink(tmp_path);
        return send_err(req, 400, "upload interrupted or write failed");
    }

    if (s_hooks.on_before_file_modify) s_hooks.on_before_file_modify(name);

    char err[96] = { 0 };
    if (!storage_mgr_commit_upload(tmp_path, name, err, sizeof(err))) {
        return send_err(req, 400, err);
    }

    if (s_hooks.on_clips_changed) s_hooks.on_clips_changed();
    return send_ok(req);
}

static esp_err_t h_api_clips_rename(httpd_req_t *req) {
    cJSON *j = read_json_body(req);
    if (!j) return send_err(req, 400, "invalid json");
    cJSON *o = cJSON_GetObjectItem(j, "old_name");
    cJSON *n = cJSON_GetObjectItem(j, "new_name");
    if (!cJSON_IsString(o) || !cJSON_IsString(n) ||
        !storage_mgr_is_valid_name(o->valuestring) || !storage_mgr_is_valid_name(n->valuestring)) {
        cJSON_Delete(j);
        return send_err(req, 400, "invalid filenames");
    }
    if (s_hooks.on_before_file_modify) s_hooks.on_before_file_modify(o->valuestring);
    bool ok = storage_mgr_rename_clip(o->valuestring, n->valuestring);
    cJSON_Delete(j);
    if (!ok) return send_err(req, 400, "rename failed");
    if (s_hooks.on_clips_changed) s_hooks.on_clips_changed();
    return send_ok(req);
}

static esp_err_t h_api_clips_delete(httpd_req_t *req) {
    cJSON *j = read_json_body(req);
    if (!j) return send_err(req, 400, "invalid json");
    cJSON *n = cJSON_GetObjectItem(j, "name");
    if (!cJSON_IsString(n) || !storage_mgr_is_valid_name(n->valuestring)) {
        cJSON_Delete(j);
        return send_err(req, 400, "invalid filename");
    }
    if (s_hooks.on_before_file_modify) s_hooks.on_before_file_modify(n->valuestring);
    bool ok = storage_mgr_delete_clip(n->valuestring);
    if (ok && s_cfg) {
        settings_set_clip_disabled(s_cfg, n->valuestring, false);
        settings_nvs_save(s_cfg);
    }
    cJSON_Delete(j);
    if (!ok) return send_err(req, 404, "delete failed");
    if (s_hooks.on_clips_changed) s_hooks.on_clips_changed();
    return send_ok(req);
}

static esp_err_t h_api_clips_toggle(httpd_req_t *req) {
    cJSON *j = read_json_body(req);
    if (!j) return send_err(req, 400, "invalid json");
    cJSON *n = cJSON_GetObjectItem(j, "name");
    cJSON *e = cJSON_GetObjectItem(j, "enabled");
    if (!cJSON_IsString(n) || !cJSON_IsBool(e)) {
        cJSON_Delete(j);
        return send_err(req, 400, "invalid params");
    }
    if (s_cfg) {
        settings_set_clip_disabled(s_cfg, n->valuestring, !cJSON_IsTrue(e));
        settings_nvs_save(s_cfg);
    }
    cJSON_Delete(j);
    return send_ok(req);
}

static esp_err_t h_api_settings_post(httpd_req_t *req) {
    cJSON *j = read_json_body(req);
    if (!j || !s_cfg) {
        if (j) cJSON_Delete(j);
        return send_err(req, 400, "invalid json");
    }

    settings_nvs_apply_json(s_cfg, j);
    settings_nvs_save(s_cfg);
    cJSON_Delete(j);
    if (s_hooks.on_settings_changed) s_hooks.on_settings_changed();
    return send_ok(req);
}

static void wifi_reconnect_task(void *arg) {
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(600));
    wifi_web_stop();
    vTaskDelay(pdMS_TO_TICKS(200));
    wifi_web_start();
    vTaskDelete(NULL);
}

static esp_err_t h_api_wifi_post(httpd_req_t *req) {
    cJSON *j = read_json_body(req);
    if (!j || !s_cfg) {
        if (j) cJSON_Delete(j);
        return send_err(req, 400, "invalid json");
    }
    cJSON *ssid = cJSON_GetObjectItem(j, "ssid");
    cJSON *pass = cJSON_GetObjectItem(j, "password");
    if (!cJSON_IsString(ssid) || strlen(ssid->valuestring) == 0) {
        cJSON_Delete(j);
        return send_err(req, 400, "missing ssid");
    }

    strncpy(s_cfg->wifi_ssid, ssid->valuestring, sizeof(s_cfg->wifi_ssid) - 1);
    s_cfg->wifi_ssid[sizeof(s_cfg->wifi_ssid) - 1] = '\0';
    if (cJSON_IsString(pass)) {
        strncpy(s_cfg->wifi_pass, pass->valuestring, sizeof(s_cfg->wifi_pass) - 1);
        s_cfg->wifi_pass[sizeof(s_cfg->wifi_pass) - 1] = '\0';
    } else {
        s_cfg->wifi_pass[0] = '\0';
    }
    settings_nvs_save_wifi(s_cfg->wifi_ssid, s_cfg->wifi_pass);
    cJSON_Delete(j);

    send_ok(req);
    xTaskCreate(wifi_reconnect_task, "wifi_reconn", 4096, NULL, 5, NULL);
    return ESP_OK;
}

static uint16_t parse_signal_color(const char *s) {
    if (!s || !s[0]) return (uint16_t)(((75 & 0xF8u) << 8) | ((235 & 0xFCu) << 3) | (255 >> 3));
    if (s[0] == '#' && strlen(s) == 7) {
        unsigned r = 0, g = 0, b = 0;
        if (sscanf(s + 1, "%02x%02x%02x", &r, &g, &b) == 3) {
            return (uint16_t)(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
        }
    }
    if (strcasecmp(s, "amber") == 0 || strcasecmp(s, "yellow") == 0)
        return (uint16_t)(((255 & 0xF8u) << 8) | ((195 & 0xFCu) << 3) | (70 >> 3));
    if (strcasecmp(s, "red") == 0 || strcasecmp(s, "error") == 0)
        return (uint16_t)(((255 & 0xF8u) << 8) | ((82 & 0xFCu) << 3) | (82 >> 3));
    if (strcasecmp(s, "green") == 0 || strcasecmp(s, "ok") == 0)
        return (uint16_t)(((70 & 0xF8u) << 8) | ((240 & 0xFCu) << 3) | (145 >> 3));
    if (strcasecmp(s, "violet") == 0 || strcasecmp(s, "purple") == 0)
        return (uint16_t)(((205 & 0xF8u) << 8) | ((125 & 0xFCu) << 3) | (255 >> 3));
    if (strcasecmp(s, "white") == 0)
        return (uint16_t)(((245 & 0xF8u) << 8) | ((250 & 0xFCu) << 3) | (255 >> 3));
    return (uint16_t)(((75 & 0xF8u) << 8) | ((235 & 0xFCu) << 3) | (255 >> 3));
}

static esp_err_t h_api_signal(httpd_req_t *req) {
    cJSON *j = read_json_body(req);
    if (!j) return send_err(req, 400, "invalid json");
    cJSON *lbl = cJSON_GetObjectItem(j, "label");
    cJSON *col = cJSON_GetObjectItem(j, "color");
    cJSON *ttl = cJSON_GetObjectItem(j, "ttl_sec");
    cJSON *sfx = cJSON_GetObjectItem(j, "sfx");

    const char *label = (lbl && cJSON_IsString(lbl)) ? lbl->valuestring : "SIGNAL";
    uint16_t c565 = parse_signal_color((col && cJSON_IsString(col)) ? col->valuestring : "amber");
    int ttl_sec = (ttl && cJSON_IsNumber(ttl)) ? ttl->valueint : 20;
    if (ttl_sec < 0) ttl_sec = 0; else if (ttl_sec > 3600) ttl_sec = 3600;
    bool play_sfx = (sfx && cJSON_IsBool(sfx)) ? cJSON_IsTrue(sfx) : true;

    if (s_hooks.on_signal) s_hooks.on_signal(label, c565, ttl_sec, play_sfx);
    cJSON_Delete(j);
    return send_ok(req);
}

static esp_err_t h_api_reboot(httpd_req_t *req) {
    send_ok(req);
    if (s_hooks.on_request_reboot) s_hooks.on_request_reboot();
    return ESP_OK;
}

static esp_err_t h_api_poweroff(httpd_req_t *req) {
    send_ok(req);
    if (s_hooks.on_request_poweroff) s_hooks.on_request_poweroff();
    return ESP_OK;
}

static void start_http_server(void) {
    if (s_httpd) return;
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 20;
    cfg.stack_size = 8192;
    cfg.recv_wait_timeout = 15;
    cfg.send_wait_timeout = 15;

    if (httpd_start(&s_httpd, &cfg) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        return;
    }

    static const httpd_uri_t uris[] = {
        { "/",                   HTTP_GET,  h_index,             NULL },
        { "/api/status",         HTTP_GET,  h_api_status,        NULL },
        { "/api/clips",          HTTP_GET,  h_api_clips_list,    NULL },
        { "/api/clips/play",     HTTP_POST, h_api_clips_play,    NULL },
        { "/api/clips/upload",   HTTP_POST, h_api_clips_upload,  NULL },
        { "/api/clips/rename",   HTTP_POST, h_api_clips_rename,  NULL },
        { "/api/clips/delete",   HTTP_POST, h_api_clips_delete,  NULL },
        { "/api/clips/toggle",   HTTP_POST, h_api_clips_toggle,  NULL },
        { "/api/settings",       HTTP_GET,  h_api_status,        NULL },
        { "/api/settings",       HTTP_POST, h_api_settings_post, NULL },
        { "/api/signal",         HTTP_POST, h_api_signal,        NULL },
        { "/api/wifi",           HTTP_POST, h_api_wifi_post,     NULL },
        { "/api/system/reboot",  HTTP_POST, h_api_reboot,        NULL },
        { "/api/system/poweroff",HTTP_POST, h_api_poweroff,      NULL },
        { "/generate_204",       HTTP_GET,  h_captive_redirect,  NULL },
        { "/hotspot-detect.html",HTTP_GET,  h_captive_redirect,  NULL },
        { "/fwlink",             HTTP_GET,  h_captive_redirect,  NULL },
        { "/connecttest.txt",    HTTP_GET,  h_captive_redirect,  NULL },
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(s_httpd, &uris[i]);
    }
    ESP_LOGI(TAG, "HTTP server started on port 80");
}

static void stop_http_server(void) {
    if (s_httpd) {
        httpd_stop(s_httpd);
        s_httpd = NULL;
    }
}

/* ===== Wi-Fi Events & Lifecycle ===== */

static volatile bool s_scanning = false;

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data) {
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (!s_scanning) esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_sta_connected = false;
        if (s_sta_retries < MAX_STA_RETRIES && s_active && !s_ap_mode) {
            s_sta_retries++;
            esp_wifi_connect();
        } else if (s_wifi_eg) {
            xEventGroupSetBits(s_wifi_eg, BIT_STA_FAIL);
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        s_sta_connected = true;
        s_sta_retries = 0;
        ESP_LOGI(TAG, "STA connected: http://%s (http://lumicube.local)", s_ip);
        if (s_wifi_eg) xEventGroupSetBits(s_wifi_eg, BIT_STA_GOT_IP);
    }
}

void wifi_web_init(lumi_settings_t *settings, const wifi_web_hooks_t *hooks) {
    s_cfg = settings;
    if (hooks) s_hooks = *hooks;
    if (s_inited) return;

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    s_netif_sta = esp_netif_create_default_wifi_sta();
    s_netif_ap  = esp_netif_create_default_wifi_ap();

    wifi_init_config_t init_cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&init_cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &on_wifi_event, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &on_wifi_event, NULL));

    s_wifi_eg = xEventGroupCreate();
    s_inited = true;
}

static void start_ap_mode(void) {
    uint8_t mac[6] = { 0 };
    esp_read_mac(mac, ESP_MAC_WIFI_SOFTAP);
    snprintf(s_ssid, sizeof(s_ssid), "LumiCube-%02X%02X", mac[4], mac[5]);
    strncpy(s_ip, "192.168.4.1", sizeof(s_ip) - 1);
    s_ap_mode = true;
    s_sta_connected = false;

    wifi_config_t ap_cfg;
    memset(&ap_cfg, 0, sizeof(ap_cfg));
    strncpy((char *)ap_cfg.ap.ssid, s_ssid, sizeof(ap_cfg.ap.ssid) - 1);
    ap_cfg.ap.ssid_len = (uint8_t)strlen(s_ssid);
    ap_cfg.ap.channel = 6;
    ap_cfg.ap.max_connection = 4;
    ap_cfg.ap.authmode = WIFI_AUTH_OPEN;

    esp_wifi_stop();
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_AP));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &ap_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    if (!s_dns_task) {
        s_dns_run = true;
        xTaskCreate(dns_task_fn, "captive_dns", 3072, NULL, 3, &s_dns_task);
    }
    ESP_LOGI(TAG, "AP mode active: SSID=%s IP=%s", s_ssid, s_ip);
}

static void start_mdns(void) {
    if (s_mdns_started) return;
    if (mdns_init() == ESP_OK) {
        mdns_hostname_set("lumicube");
        mdns_instance_name_set("LumiCube V1 Prism Player");
        mdns_service_add("LumiCube Web", "_http", "_tcp", 80, NULL, 0);
        s_mdns_started = true;
    }
}

void wifi_web_start(void) {
    if (!s_inited || s_active) return;
    s_active = true;
    s_ap_mode = false;
    s_sta_connected = false;
    s_ip[0] = '\0';
    s_ssid[0] = '\0';

    bool sta_ok = false;
    if (s_cfg && s_cfg->wifi_ssid[0]) {
        strncpy(s_ssid, s_cfg->wifi_ssid, sizeof(s_ssid) - 1);
        wifi_config_t sta_cfg;
        memset(&sta_cfg, 0, sizeof(sta_cfg));
        strncpy((char *)sta_cfg.sta.ssid, s_cfg->wifi_ssid, sizeof(sta_cfg.sta.ssid) - 1);
        strncpy((char *)sta_cfg.sta.password, s_cfg->wifi_pass, sizeof(sta_cfg.sta.password) - 1);
        sta_cfg.sta.threshold.authmode = s_cfg->wifi_pass[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;

        xEventGroupClearBits(s_wifi_eg, BIT_STA_GOT_IP | BIT_STA_FAIL);
        s_sta_retries = 0;

        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
        ESP_ERROR_CHECK(esp_wifi_start());

        EventBits_t bits = xEventGroupWaitBits(s_wifi_eg, BIT_STA_GOT_IP | BIT_STA_FAIL,
                                               pdFALSE, pdFALSE, pdMS_TO_TICKS(12000));
        sta_ok = (bits & BIT_STA_GOT_IP) != 0;
    }

    if (sta_ok) {
        start_mdns();
        start_sntp();
    } else {
        start_ap_mode();
    }
    start_http_server();
}

void wifi_web_stop(void) {
    if (!s_active) return;
    s_active = false;
    s_dns_run = false;
    stop_http_server();
    stop_sntp();
    if (s_mdns_started) {
        mdns_free();
        s_mdns_started = false;
    }
    esp_wifi_stop();
    s_ap_mode = false;
    s_sta_connected = false;
    s_ip[0] = '\0';
    ESP_LOGI(TAG, "Wi-Fi management stopped");
}

bool wifi_web_connect_sta_sync(const char *ssid, const char *pass,
                               char *out_ip, size_t ip_sz, int timeout_ms) {
    if (!s_inited || !ssid || !ssid[0]) return false;
    if (s_active) wifi_web_stop();

    if (s_cfg) {
        snprintf(s_cfg->wifi_ssid, sizeof(s_cfg->wifi_ssid), "%.32s", ssid);
        snprintf(s_cfg->wifi_pass, sizeof(s_cfg->wifi_pass), "%.64s", pass ? pass : "");
        settings_nvs_save_wifi(s_cfg->wifi_ssid, s_cfg->wifi_pass);
    }

    s_active = true;
    s_ap_mode = false;
    s_sta_connected = false;
    s_ip[0] = '\0';
    snprintf(s_ssid, sizeof(s_ssid), "%.32s", ssid);

    wifi_config_t sta_cfg;
    memset(&sta_cfg, 0, sizeof(sta_cfg));
    snprintf((char *)sta_cfg.sta.ssid, sizeof(sta_cfg.sta.ssid), "%.31s", ssid);
    if (pass && pass[0]) {
        snprintf((char *)sta_cfg.sta.password, sizeof(sta_cfg.sta.password), "%.63s", pass);
        sta_cfg.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    } else {
        sta_cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;
    }

    xEventGroupClearBits(s_wifi_eg, BIT_STA_GOT_IP | BIT_STA_FAIL);
    s_sta_retries = 0;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
    ESP_ERROR_CHECK(esp_wifi_start());

    EventBits_t bits = xEventGroupWaitBits(s_wifi_eg, BIT_STA_GOT_IP | BIT_STA_FAIL,
                                           pdFALSE, pdFALSE, pdMS_TO_TICKS(timeout_ms));
    if (bits & BIT_STA_GOT_IP) {
        start_mdns();
        start_sntp();
        start_http_server();
        if (out_ip && ip_sz > 0) snprintf(out_ip, ip_sz, "%.19s", s_ip);
        return true;
    }

    wifi_web_stop();
    return false;
}

int wifi_web_scan_sync(wifi_scan_ap_t *out, int max_count) {
    if (!s_inited || !out || max_count <= 0) return 0;

    bool started_temp = false;
    bool switched_apsta = false;
    s_scanning = true;

    if (!s_active) {
        esp_wifi_set_mode(WIFI_MODE_STA);
        if (esp_wifi_start() != ESP_OK) {
            s_scanning = false;
            return 0;
        }
        started_temp = true;
    } else if (s_ap_mode) {
        esp_wifi_set_mode(WIFI_MODE_APSTA);
        switched_apsta = true;
    }

    wifi_scan_config_t sc = {
        .ssid = NULL,
        .bssid = NULL,
        .channel = 0,
        .show_hidden = false,
        .scan_type = WIFI_SCAN_TYPE_ACTIVE,
        .scan_time = { .active = { .min = 80, .max = 180 } },
    };

    int found = 0;
    if (esp_wifi_scan_start(&sc, true) == ESP_OK) {
        uint16_t ap_num = 0;
        esp_wifi_scan_get_ap_num(&ap_num);
        if (ap_num > 24) ap_num = 24;
        if (ap_num > 0) {
            wifi_ap_record_t *recs = calloc(ap_num, sizeof(wifi_ap_record_t));
            if (recs) {
                if (esp_wifi_scan_get_ap_records(&ap_num, recs) == ESP_OK) {
                    /* Deduplicate by SSID, keeping strongest RSSI */
                    for (uint16_t i = 0; i < ap_num; i++) {
                        const char *ssid = (const char *)recs[i].ssid;
                        if (!ssid[0]) continue;
                        int dup = -1;
                        for (int j = 0; j < found; j++) {
                            if (strcmp(out[j].ssid, ssid) == 0) { dup = j; break; }
                        }
                        if (dup >= 0) {
                            if (recs[i].rssi > out[dup].rssi) out[dup].rssi = recs[i].rssi;
                        } else if (found < max_count) {
                            snprintf(out[found].ssid, sizeof(out[found].ssid), "%.32s", ssid);
                            out[found].rssi = recs[i].rssi;
                            out[found].secure = (recs[i].authmode != WIFI_AUTH_OPEN);
                            found++;
                        }
                    }
                    /* Simple insertion sort by RSSI descending */
                    for (int i = 1; i < found; i++) {
                        wifi_scan_ap_t key = out[i];
                        int j = i - 1;
                        while (j >= 0 && out[j].rssi < key.rssi) {
                            out[j + 1] = out[j];
                            j--;
                        }
                        out[j + 1] = key;
                    }
                }
                free(recs);
            }
        }
    }

    if (switched_apsta) {
        esp_wifi_set_mode(WIFI_MODE_AP);
    } else if (started_temp) {
        esp_wifi_stop();
    }
    s_scanning = false;
    return found;
}

bool wifi_web_is_active(void) {
    return s_active;
}

wifi_status_t wifi_web_get_status(void) {
    wifi_status_t st;
    memset(&st, 0, sizeof(st));
    st.active = s_active;
    st.ap_mode = s_ap_mode;
    st.sta_connected = s_sta_connected;
    strncpy(st.ssid, s_ssid, sizeof(st.ssid) - 1);
    strncpy(st.ip, s_ip, sizeof(st.ip) - 1);
    return st;
}
