#include "serial_prov.h"
#include "wifi_web.h"
#include "driver/usb_serial_jtag.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include <stdio.h>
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

static serial_prov_hooks_t s_hooks;

static void write_raw(const uint8_t *data, size_t len) {
    usb_serial_jtag_write_bytes(data, len, pdMS_TO_TICKS(200));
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

static void serial_prov_task(void *arg) {
    (void)arg;
    /* Improv binary frame parser state */
    uint8_t ibuf[270];
    int ipos = 0;
    int iexpected = 0;

    while (1) {
        uint8_t ch = 0;
        int n = usb_serial_jtag_read_bytes(&ch, 1, pdMS_TO_TICKS(100));
        if (n <= 0) continue;

        /* Feed Improv Serial frame detector ("IMPROV" header) */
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
            }
        }
    }
}

void serial_prov_start(const serial_prov_hooks_t *hooks) {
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
