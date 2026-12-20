#include "serial_prov.h"
#include "wifi_web.h"
#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "cJSON.h"
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "serial_prov";

/* Improv Serial v1 constants (https://www.improv-wifi.com/serial/) */
#define IMPROV_VER            0x01
#define IMPROV_TYPE_STATE     0x01
#define IMPROV_TYPE_ERROR     0x02
#define IMPROV_TYPE_RPC       0x03
#define IMPROV_TYPE_RPC_RES   0x04

#define IMPROV_STATE_AUTH     0x02
#define IMPROV_STATE_PROV     0x03
#define IMPROV_STATE_DONE     0x04

#define IMPROV_ERR_NONE       0x00
#define IMPROV_ERR_INVALID    0x01
#define IMPROV_ERR_UNKNOWN    0x02
#define IMPROV_ERR_CONNECT    0x03

#define IMPROV_CMD_WIFI       0x01
#define IMPROV_CMD_STATE      0x02
#define IMPROV_CMD_INFO       0x03
#define IMPROV_CMD_SCAN       0x04

static lumi_settings_t *s_cfg = NULL;
static serial_prov_hooks_t s_hooks;

static void write_raw(const uint8_t *data, size_t len) {
    usb_serial_jtag_write_bytes(data, len, pdMS_TO_TICKS(200));
}

static void write_line(const char *str) {
    write_raw((const uint8_t *)str, strlen(str));
    const uint8_t nl = '\n';
    write_raw(&nl, 1);
}

static void improv_send_packet(uint8_t type, const uint8_t *data, uint8_t len) {
    uint8_t pkt[272];
    pkt[0] = '\n'; /* Isolate from any preceding ESP_LOG output (excluded from checksum) */
    memcpy(pkt + 1, "IMPROV", 6);
    pkt[7] = IMPROV_VER;
    pkt[8] = type;
    pkt[9] = len;
    if (len > 0 && data) {
        memcpy(pkt + 10, data, len);
    }
    uint8_t csum = 0;
    for (int i = 1; i < 10 + len; i++) csum = (uint8_t)(csum + pkt[i]);
    pkt[10 + len] = csum;
    pkt[11 + len] = '\n';
    write_raw(pkt, (size_t)(12 + len));
}

static void improv_send_state(uint8_t state) {
    improv_send_packet(IMPROV_TYPE_STATE, &state, 1);
}

static void improv_send_error(uint8_t err) {
    improv_send_packet(IMPROV_TYPE_ERROR, &err, 1);
}

static void improv_send_rpc_strings(uint8_t cmd, const char *const *strs, int count) {
    uint8_t buf[240];
    int pos = 2;
    for (int i = 0; i < count; i++) {
        size_t l = strlen(strs[i]);
        if (pos + 1 + (int)l >= (int)sizeof(buf)) break;
        buf[pos++] = (uint8_t)l;
        memcpy(buf + pos, strs[i], l);
        pos += (int)l;
    }
    buf[0] = cmd;
    buf[1] = (uint8_t)(pos - 2);
    improv_send_packet(IMPROV_TYPE_RPC_RES, buf, (uint8_t)pos);
}

static void handle_improv_rpc(const uint8_t *data, uint8_t len) {
    if (len < 2) {
        improv_send_error(IMPROV_ERR_INVALID);
        return;
    }
    uint8_t cmd = data[0];

    if (cmd == IMPROV_CMD_STATE) {
        wifi_status_t ws = wifi_web_get_status();
        if (ws.active && ws.sta_connected && ws.ip[0]) {
            improv_send_state(IMPROV_STATE_DONE);
            char url[40];
            snprintf(url, sizeof(url), "http://%.24s", ws.ip);
            const char *urls[1] = { url };
            improv_send_rpc_strings(IMPROV_CMD_STATE, urls, 1);
        } else {
            improv_send_state(IMPROV_STATE_AUTH);
        }
        return;
    }

    if (cmd == IMPROV_CMD_INFO) {
        const char *info[4] = { "LumiCube", "v5.0", "ESP32-S3", "LumiCube" };
        improv_send_rpc_strings(IMPROV_CMD_INFO, info, 4);
        return;
    }

    if (cmd == IMPROV_CMD_SCAN) {
        wifi_scan_ap_t aps[16];
        int n = wifi_web_scan_sync(aps, 16);
        for (int i = 0; i < n; i++) {
            char rssi_str[12];
            snprintf(rssi_str, sizeof(rssi_str), "%d", (int)aps[i].rssi);
            const char *strs[3] = {
                aps[i].ssid,
                rssi_str,
                aps[i].secure ? "YES" : "NO",
            };
            improv_send_rpc_strings(IMPROV_CMD_SCAN, strs, 3);
        }
        /* Termination result per Improv Serial v1 spec */
        improv_send_rpc_strings(IMPROV_CMD_SCAN, NULL, 0);
        return;
    }

    if (cmd == IMPROV_CMD_WIFI) {
        improv_send_error(IMPROV_ERR_NONE);
        if (len < 4) {
            improv_send_error(IMPROV_ERR_INVALID);
            return;
        }
        uint8_t ssid_len = data[2];
        if (3 + ssid_len >= len) {
            improv_send_error(IMPROV_ERR_INVALID);
            return;
        }
        uint8_t pass_len = data[3 + ssid_len];
        if (4 + ssid_len + pass_len > len) {
            improv_send_error(IMPROV_ERR_INVALID);
            return;
        }

        char ssid[LUMI_MAX_SSID] = { 0 };
        char pass[LUMI_MAX_PASS] = { 0 };
        size_t sl = ssid_len < sizeof(ssid) - 1 ? ssid_len : sizeof(ssid) - 1;
        size_t pl = pass_len < sizeof(pass) - 1 ? pass_len : sizeof(pass) - 1;
        memcpy(ssid, data + 3, sl);
        memcpy(pass, data + 4 + ssid_len, pl);

        improv_send_state(IMPROV_STATE_PROV);
        char ip[24] = { 0 };
        if (wifi_web_connect_sta_sync(ssid, pass, ip, sizeof(ip), 15000)) {
            improv_send_state(IMPROV_STATE_DONE);
            char url[40];
            snprintf(url, sizeof(url), "http://%.24s", ip);
            const char *urls[1] = { url };
            improv_send_rpc_strings(IMPROV_CMD_WIFI, urls, 1);
            if (s_hooks.on_settings_changed) s_hooks.on_settings_changed();
        } else {
            improv_send_error(IMPROV_ERR_CONNECT);
            improv_send_state(IMPROV_STATE_AUTH);
        }
        return;
    }

    improv_send_error(IMPROV_ERR_UNKNOWN);
}

static void write_lumi_ok_json(cJSON *j) {
    char *s = cJSON_PrintUnformatted(j);
    if (!s) return;
    size_t slen = strlen(s);
    size_t total = slen + 10; /* "\nLUMI_OK " + s + "\n" */
    char *buf = malloc(total + 1);
    if (buf) {
        buf[0] = '\n';
        memcpy(buf + 1, "LUMI_OK ", 8);
        memcpy(buf + 9, s, slen);
        buf[9 + slen] = '\n';
        write_raw((const uint8_t *)buf, total);
        free(buf);
    }
    free(s);
}

static void handle_lumi_scan(void) {
    wifi_scan_ap_t aps[16];
    int n = wifi_web_scan_sync(aps, 16);
    cJSON *j = cJSON_CreateObject();
    cJSON *arr = cJSON_AddArrayToObject(j, "aps");
    for (int i = 0; i < n; i++) {
        cJSON *o = cJSON_CreateObject();
        cJSON_AddStringToObject(o, "ssid", aps[i].ssid);
        cJSON_AddNumberToObject(o, "rssi", aps[i].rssi);
        cJSON_AddBoolToObject(o, "sec", aps[i].secure);
        cJSON_AddItemToArray(arr, o);
    }
    write_lumi_ok_json(j);
    cJSON_Delete(j);
}

static void handle_lumi_get(void) {
    if (!s_cfg) return;
    wifi_status_t ws = wifi_web_get_status();
    cJSON *j = cJSON_CreateObject();
    settings_nvs_to_json(s_cfg, j);
    cJSON_AddBoolToObject(j, "wifi_active", ws.active);
    cJSON_AddStringToObject(j, "ip", ws.ip);

    write_lumi_ok_json(j);
    cJSON_Delete(j);
}

static void handle_lumi_set(const char *json_str) {
    if (!s_cfg || !json_str) return;
    cJSON *j = cJSON_Parse(json_str);
    if (!j) {
        write_line("LUMI_ERR invalid_json");
        return;
    }

    settings_nvs_apply_json(s_cfg, j);

    cJSON *v;
    bool connect_wifi = false;
    char new_ssid[LUMI_MAX_SSID] = { 0 };
    char new_pass[LUMI_MAX_PASS] = { 0 };
    if ((v = cJSON_GetObjectItem(j, "wifi_ssid")) && cJSON_IsString(v) && v->valuestring[0]) {
        snprintf(new_ssid, sizeof(new_ssid), "%.32s", v->valuestring);
        snprintf(s_cfg->wifi_ssid, sizeof(s_cfg->wifi_ssid), "%.32s", v->valuestring);
        cJSON *vp = cJSON_GetObjectItem(j, "wifi_pass");
        if (vp && cJSON_IsString(vp)) {
            snprintf(new_pass, sizeof(new_pass), "%.64s", vp->valuestring);
            snprintf(s_cfg->wifi_pass, sizeof(s_cfg->wifi_pass), "%.64s", vp->valuestring);
        }
        connect_wifi = true;
    }

    settings_nvs_save(s_cfg);
    cJSON_Delete(j);
    if (s_hooks.on_settings_changed) s_hooks.on_settings_changed();

    if (connect_wifi) {
        char ip[24] = { 0 };
        bool ok = wifi_web_connect_sta_sync(new_ssid, new_pass, ip, sizeof(ip), 15000);
        char resp[128];
        int len = snprintf(resp, sizeof(resp), "\nLUMI_OK {\"saved\":true,\"wifi_connected\":%s,\"ip\":\"%.20s\"}\n",
                           ok ? "true" : "false", ip);
        if (len > 0) write_raw((const uint8_t *)resp, (size_t)len);
    } else {
        const char *ok_msg = "\nLUMI_OK {\"saved\":true}\n";
        write_raw((const uint8_t *)ok_msg, strlen(ok_msg));
    }
}

static void serial_prov_task(void *arg) {
    (void)arg;
    uint8_t line[512];
    int pos = 0;

    /* Improv binary frame parser state */
    uint8_t ibuf[270];
    int ipos = 0;
    int iexpected = 0;

    while (1) {
        uint8_t ch = 0;
        int n = usb_serial_jtag_read_bytes(&ch, 1, pdMS_TO_TICKS(100));
        if (n <= 0) continue;

        /* 1) Feed Improv Serial frame detector ("IMPROV" header) */
        if (ipos < 6) {
            if (ch == (uint8_t)"IMPROV"[ipos]) {
                ibuf[ipos++] = ch;
                if (ipos == 6) iexpected = 0;
            } else {
                ipos = (ch == 'I') ? 1 : 0;
                if (ipos == 1) ibuf[0] = 'I';
            }
        } else {
            ibuf[ipos++] = ch;
            if (ipos == 9) {
                iexpected = 9 + ibuf[8] + 1; /* header(6)+ver+type+len+payload+checksum */
                if (iexpected > (int)sizeof(ibuf)) {
                    ipos = 0;
                    iexpected = 0;
                }
            }
            if (iexpected > 0 && ipos >= iexpected) {
                uint8_t csum = 0;
                for (int i = 0; i < iexpected - 1; i++) csum = (uint8_t)(csum + ibuf[i]);
                if (ibuf[6] == IMPROV_VER && csum == ibuf[iexpected - 1]) {
                    if (ibuf[7] == IMPROV_TYPE_RPC) {
                        handle_improv_rpc(ibuf + 9, ibuf[8]);
                    }
                } else {
                    improv_send_error(IMPROV_ERR_INVALID);
                }
                ipos = 0;
                iexpected = 0;
                pos = 0;
                continue;
            }
        }

        /* 2) Feed ASCII line detector for LUMI_GET / LUMI_SET */
        if (ch == '\n' || ch == '\r') {
            if (pos > 0) {
                line[pos] = '\0';
                const char *s = (const char *)line;
                if (strcmp(s, "LUMI_GET") == 0) {
                    handle_lumi_get();
                } else if (strcmp(s, "LUMI_SCAN") == 0) {
                    handle_lumi_scan();
                } else if (strncmp(s, "LUMI_SET ", 9) == 0) {
                    handle_lumi_set(s + 9);
                }
                pos = 0;
            }
        } else if (ch >= 0x20 && ch < 0x7F && pos < (int)sizeof(line) - 1) {
            line[pos++] = ch;
        }
    }
}

void serial_prov_start(lumi_settings_t *settings, const serial_prov_hooks_t *hooks) {
    s_cfg = settings;
    if (hooks) s_hooks = *hooks;

    usb_serial_jtag_driver_config_t cfg = {
        .rx_buffer_size = 1024,
        .tx_buffer_size = 1024,
    };
    esp_err_t ret = usb_serial_jtag_driver_install(&cfg);
    if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
        ESP_LOGW(TAG, "usb_serial_jtag_driver_install failed: %s", esp_err_to_name(ret));
        return;
    }

    xTaskCreate(serial_prov_task, "serial_prov", 6144, NULL, 4, NULL);
    ESP_LOGI(TAG, "Improv Wi-Fi Serial listener started");
}
