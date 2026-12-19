#include "rtc_pcf85063.h"
#include "board_pins.h"
#include "esp_log.h"

static const char *TAG = "pcf85063";

#define REG_SECONDS     0x04
#define RTC_CACHE_US    500000

static i2c_master_dev_handle_t s_dev;
static int64_t s_last_us = -RTC_CACHE_US;
static rtc_time_t s_cached;

static uint8_t bcd2bin(uint8_t v) { return (uint8_t)((v & 0x0F) + ((v >> 4) * 10)); }
static uint8_t bin2bcd(uint8_t v) { return (uint8_t)(((v / 10) << 4) | (v % 10)); }

static bool rdn(uint8_t reg, uint8_t *buf, size_t len) {
    return s_dev && i2c_master_transmit_receive(s_dev, &reg, 1, buf, len, 50) == ESP_OK;
}

static bool wrn(uint8_t reg, const uint8_t *data, size_t len) {
    uint8_t buf[16];
    if (!s_dev || len + 1 > sizeof(buf)) return false;
    buf[0] = reg;
    for (size_t i = 0; i < len; i++) buf[1 + i] = data[i];
    return i2c_master_transmit(s_dev, buf, len + 1, 50) == ESP_OK;
}

bool rtc_pcf85063_init(i2c_master_bus_handle_t bus) {
    if (!bus || i2c_master_probe(bus, I2C_ADDR_PCF85063, 50) != ESP_OK) {
        ESP_LOGW(TAG, "PCF85063 not found");
        return false;
    }

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = I2C_ADDR_PCF85063,
        .scl_speed_hz = I2C_BUS_FREQ_HZ,
    };
    if (i2c_master_bus_add_device(bus, &cfg, &s_dev) != ESP_OK) {
        s_dev = NULL;
        return false;
    }

    uint8_t t[7] = { 0 };
    if (rdn(REG_SECONDS, t, sizeof(t))) {
        if (t[0] & 0x80) {
            int hh = (__TIME__[0] - '0') * 10 + (__TIME__[1] - '0');
            int mm = (__TIME__[3] - '0') * 10 + (__TIME__[4] - '0');
            int ss = (__TIME__[6] - '0') * 10 + (__TIME__[7] - '0');
            rtc_pcf85063_set_time(2026, 1, 1, hh, mm, ss);
            ESP_LOGI(TAG, "PCF85063 OS flag cleared; seeded to %02d:%02d:%02d", hh, mm, ss);
        } else {
            ESP_LOGI(TAG, "PCF85063 ready (%02d:%02d:%02d)",
                     bcd2bin(t[2] & 0x3F), bcd2bin(t[1] & 0x7F), bcd2bin(t[0] & 0x7F));
        }
    }
    return true;
}

bool rtc_pcf85063_set_time(int year, int month, int day, int hour, int minute, int second) {
    if (!s_dev) return false;
    int yr2 = (year >= 2000) ? (year - 2000) : year;
    if (yr2 < 0 || yr2 > 99) yr2 = 26;
    uint8_t t[7] = {
        (uint8_t)(bin2bcd((uint8_t)second) & 0x7F),
        bin2bcd((uint8_t)minute),
        bin2bcd((uint8_t)hour),
        bin2bcd((uint8_t)day),
        0,
        bin2bcd((uint8_t)month),
        bin2bcd((uint8_t)yr2),
    };
    bool ok = wrn(REG_SECONDS, t, sizeof(t));
    if (ok) {
        s_last_us = -RTC_CACHE_US; /* invalidate cache */
    }
    return ok;
}

rtc_time_t rtc_pcf85063_read(int64_t now_us) {
    if (!s_dev) return s_cached;
    if (now_us - s_last_us < RTC_CACHE_US) {
        return s_cached;
    }
    s_last_us = now_us;

    uint8_t t[7] = { 0 };
    if (rdn(REG_SECONDS, t, sizeof(t))) {
        int sec = bcd2bin(t[0] & 0x7F);
        int min = bcd2bin(t[1] & 0x7F);
        int hr  = bcd2bin(t[2] & 0x3F);
        int day = bcd2bin(t[3] & 0x3F);
        int mon = bcd2bin(t[5] & 0x1F);
        int yr  = 2000 + bcd2bin(t[6]);
        if (hr < 24 && min < 60 && sec < 60) {
            s_cached.valid  = true;
            s_cached.year   = yr;
            s_cached.month  = mon;
            s_cached.day    = day;
            s_cached.hour   = hr;
            s_cached.minute = min;
            s_cached.second = sec;
        }
    }
    return s_cached;
}
