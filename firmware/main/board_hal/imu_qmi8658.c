#include "imu_qmi8658.h"
#include "board_pins.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "qmi8658";

#define REG_WHO_AM_I    0x00
#define REG_CTRL1       0x02
#define REG_CTRL2       0x03
#define REG_CTRL7       0x08
#define REG_AX_L        0x35
#define REG_RESET       0x60
#define WHO_AM_I_VAL    0x05

#define IMU_POLL_US     20000
#define TAP_COOLDOWN_US 900000
#define SETTLE_SAMPLES  15

static i2c_master_dev_handle_t s_dev;
static int64_t s_next_poll_us;
static int64_t s_cooldown_until_us;
static float s_lpf[3];
static float s_last_delta_g[3];
static int s_samples;

static bool wr8(uint8_t reg, uint8_t val) {
    uint8_t b[2] = { reg, val };
    return s_dev && i2c_master_transmit(s_dev, b, 2, 50) == ESP_OK;
}

static bool rdn(uint8_t reg, uint8_t *buf, size_t len) {
    return s_dev && i2c_master_transmit_receive(s_dev, &reg, 1, buf, len, 50) == ESP_OK;
}

static bool configure_chip(void) {
    (void)wr8(REG_CTRL1, 0x40);
    vTaskDelay(pdMS_TO_TICKS(5));
    (void)wr8(REG_RESET, 0xB0);
    vTaskDelay(pdMS_TO_TICKS(25));
    return wr8(REG_CTRL1, 0x40)
        && wr8(REG_CTRL2, 0x06)   /* accel +-2g, 125 Hz */
        && wr8(REG_CTRL7, 0x01);  /* accel enabled */
}

bool imu_qmi8658_init(i2c_master_bus_handle_t bus) {
    if (!bus) return false;

    uint8_t addr = I2C_ADDR_QMI8658;
    if (i2c_master_probe(bus, addr, 50) != ESP_OK) {
        addr = I2C_ADDR_QMI8658_ALT;
        if (i2c_master_probe(bus, addr, 50) != ESP_OK) {
            ESP_LOGW(TAG, "QMI8658 not found");
            return false;
        }
    }

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = I2C_BUS_FREQ_HZ,
    };
    if (i2c_master_bus_add_device(bus, &cfg, &s_dev) != ESP_OK) {
        s_dev = NULL;
        return false;
    }

    uint8_t who = 0;
    if (!rdn(REG_WHO_AM_I, &who, 1) || who != WHO_AM_I_VAL) {
        ESP_LOGW(TAG, "unexpected WHO_AM_I=0x%02X", who);
        s_dev = NULL;
        return false;
    }
    if (!configure_chip()) {
        vTaskDelay(pdMS_TO_TICKS(50));
        if (!configure_chip()) {
            ESP_LOGW(TAG, "QMI8658 config failed");
            s_dev = NULL;
            return false;
        }
    }

    s_samples = 0;
    s_next_poll_us = 0;
    s_cooldown_until_us = 0;
    ESP_LOGI(TAG, "QMI8658 ready at 0x%02X", addr);
    return true;
}

bool imu_qmi8658_poll_tap(int64_t now_us, uint8_t sensitivity) {
    if (!s_dev || now_us < s_next_poll_us) return false;
    s_next_poll_us = now_us + IMU_POLL_US;

    uint8_t raw[6];
    if (!rdn(REG_AX_L, raw, sizeof(raw))) return false;

    int16_t a[3] = {
        (int16_t)(raw[0] | (raw[1] << 8)),
        (int16_t)(raw[2] | (raw[3] << 8)),
        (int16_t)(raw[4] | (raw[5] << 8)),
    };

    if (s_samples == 0) {
        s_lpf[0] = (float)a[0];
        s_lpf[1] = (float)a[1];
        s_lpf[2] = (float)a[2];
        s_samples = 1;
        return false;
    }

    int jerk_sum = 0;
    for (int i = 0; i < 3; i++) {
        if (a[i] <= -32000 || a[i] >= 32000) continue;
        float diff = (float)a[i] - s_lpf[i];
        s_last_delta_g[i] = diff / 16384.0f; /* +-2g full scale = 16384 LSB/g */
        int ad = (int)(diff < 0.0f ? -diff : diff);
        jerk_sum += ad;
        s_lpf[i] = s_lpf[i] * 0.82f + (float)a[i] * 0.18f;
    }

    if (s_samples < SETTLE_SAMPLES) {
        s_samples++;
        return false;
    }

    /* Thresholds: 0=low(4200), 1=med(2800), 2=high(1900) */
    int thresh = (sensitivity == 0) ? 4200 : (sensitivity >= 2 ? 1900 : 2800);
    if (jerk_sum >= thresh && now_us >= s_cooldown_until_us) {
        s_cooldown_until_us = now_us + TAP_COOLDOWN_US;
        ESP_LOGI(TAG, "tap detected (jerk=%d, thresh=%d)", jerk_sum, thresh);
        return true;
    }
    return false;
}

void imu_qmi8658_get_motion(float *dx_g, float *dy_g, float *dz_g) {
    if (dx_g) *dx_g = s_last_delta_g[0];
    if (dy_g) *dy_g = s_last_delta_g[1];
    if (dz_g) *dz_g = s_last_delta_g[2];
    /* Decay slightly after read so impulse feels crisp even if IMU poll is slower */
    s_last_delta_g[0] *= 0.85f;
    s_last_delta_g[1] *= 0.85f;
    s_last_delta_g[2] *= 0.85f;
}
