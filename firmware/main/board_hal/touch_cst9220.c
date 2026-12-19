#include "touch_cst9220.h"
#include "board_pins.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdlib.h>

static const char *TAG = "cst9220";

#define CST_LIFT_US       65000
#define TAP_MAX_US        450000
#define GESTURE_COOLDOWN  280000
#define SWIPE_MIN_DX      60
#define TAP_MAX_MOVE      32

static i2c_master_dev_handle_t s_dev;
static bool s_down;
static int s_start_x, s_start_y;
static int s_last_x, s_last_y;
static int64_t s_press_us;
static int64_t s_seen_us;
static int64_t s_last_ev_us;

bool touch_cst9220_init(i2c_master_bus_handle_t bus) {
    if (!bus) return false;

    gpio_config_t rst_cfg = {
        .pin_bit_mask = (1ULL << PIN_TP_RST),
        .mode = GPIO_MODE_OUTPUT,
    };
    gpio_config(&rst_cfg);
    gpio_set_level(PIN_TP_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(10));
    gpio_set_level(PIN_TP_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(50));

    gpio_config_t int_cfg = {
        .pin_bit_mask = (1ULL << PIN_TP_INT),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
    };
    gpio_config(&int_cfg);

    if (i2c_master_probe(bus, I2C_ADDR_CST9220, 50) != ESP_OK) {
        ESP_LOGW(TAG, "CST9220 not found at 0x%02X", I2C_ADDR_CST9220);
        return false;
    }

    i2c_device_config_t dev_cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = I2C_ADDR_CST9220,
        .scl_speed_hz = I2C_BUS_FREQ_HZ,
        .flags.disable_ack_check = 1,
    };
    if (i2c_master_bus_add_device(bus, &dev_cfg, &s_dev) != ESP_OK) {
        s_dev = NULL;
        return false;
    }
    ESP_LOGI(TAG, "CST9220 touch ready");
    return true;
}

touch_event_t touch_cst9220_poll(bool locked, int64_t now_us) {
    touch_event_t ev = { .gesture = TOUCH_GESTURE_NONE, .x = 0, .y = 0 };
    if (!s_dev) return ev;

    if (locked) {
        s_down = false;
        return ev;
    }

    static const uint8_t cmd[2] = { 0xD0, 0x00 };
    static const uint8_t ack[3] = { 0xD0, 0x00, 0xAB };
    uint8_t d[10] = { 0 };
    bool finger = false;
    bool said_empty = false;

    if (i2c_master_transmit_receive(s_dev, cmd, sizeof(cmd), d, sizeof(d), 20) == ESP_OK) {
        i2c_master_transmit(s_dev, ack, sizeof(ack), 20);
        finger = (d[6] == 0xAB) && (d[5] & 0x7F) && ((d[0] & 0x0F) == 0x06);
        said_empty = (d[6] == 0xAB) && (d[0] != 0xAB) && !finger;
    }

    if (finger) {
        int rx = (d[1] << 4) | (d[3] >> 4);
        int ry = (d[2] << 4) | (d[3] & 0x0F);
        int tx = (PANEL_WIDTH - 1) - ry;
        int ty = rx;
        if (tx < 0) tx = 0; else if (tx >= PANEL_WIDTH) tx = PANEL_WIDTH - 1;
        if (ty < 0) ty = 0; else if (ty >= PANEL_HEIGHT) ty = PANEL_HEIGHT - 1;

        if (!s_down) {
            s_press_us = now_us;
            s_start_x = tx;
            s_start_y = ty;
        }
        s_last_x = tx;
        s_last_y = ty;
        s_seen_us = now_us;
        s_down = true;
    } else if (s_down) {
        if (said_empty || (now_us - s_seen_us > CST_LIFT_US)) {
            s_down = false;
            if ((now_us - s_last_ev_us) >= GESTURE_COOLDOWN) {
                int dx = s_last_x - s_start_x;
                int dy = s_last_y - s_start_y;
                int adx = abs(dx);
                int ady = abs(dy);

                if (adx >= SWIPE_MIN_DX && adx * 2 > ady * 3) {
                    ev.gesture = (dx < 0) ? TOUCH_GESTURE_SWIPE_LEFT : TOUCH_GESTURE_SWIPE_RIGHT;
                    ev.x = s_last_x;
                    ev.y = s_last_y;
                    s_last_ev_us = now_us;
                } else if ((now_us - s_press_us) <= TAP_MAX_US && adx <= TAP_MAX_MOVE && ady <= TAP_MAX_MOVE) {
                    ev.gesture = TOUCH_GESTURE_TAP;
                    ev.x = s_last_x;
                    ev.y = s_last_y;
                    s_last_ev_us = now_us;
                }
            }
        }
    }
    return ev;
}
