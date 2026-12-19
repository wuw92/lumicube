#include "pmu_axp2101.h"
#include "board_pins.h"
#include "esp_log.h"

static const char *TAG = "axp2101";

#define REG_STATUS1       0x00
#define REG_STATUS2       0x01
#define REG_COMMON_CFG    0x10
#define REG_PWRKEY_CFG    0x27
#define REG_IRQ_EN1       0x41
#define REG_IRQ_ST0       0x48
#define REG_IRQ_ST1       0x49
#define REG_IRQ_ST2       0x4A
#define REG_PRECHG_CURR   0x61
#define REG_ICC_CURR      0x62
#define REG_TERM_CURR     0x63
#define REG_BAT_PERCENT   0xA4

#define KEY_EDGE_WINDOW_US 4000000
#define BAT_CACHE_US       1000000

static i2c_master_dev_handle_t s_dev;
static int64_t s_key_down_us = -KEY_EDGE_WINDOW_US;
static int64_t s_last_bat_us = -BAT_CACHE_US;
static battery_status_t s_cached_bat;

static bool rd(uint8_t reg, uint8_t *val) {
    return s_dev && i2c_master_transmit_receive(s_dev, &reg, 1, val, 1, 100) == ESP_OK;
}

static bool wr(uint8_t reg, uint8_t val) {
    uint8_t b[2] = { reg, val };
    return s_dev && i2c_master_transmit(s_dev, b, 2, 100) == ESP_OK;
}

bool pmu_axp2101_init(i2c_master_bus_handle_t bus) {
    if (!bus || i2c_master_probe(bus, I2C_ADDR_AXP2101, 50) != ESP_OK) {
        ESP_LOGW(TAG, "AXP2101 not found");
        return false;
    }

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = I2C_ADDR_AXP2101,
        .scl_speed_hz = I2C_BUS_FREQ_HZ,
    };
    if (i2c_master_bus_add_device(bus, &cfg, &s_dev) != ESP_OK) {
        s_dev = NULL;
        return false;
    }

    /* Safe charge current for AMOLED-2.16 cell: 500 mA (code 11), precharge/term 100 mA (code 4) */
    uint8_t v = 0;
    if (rd(REG_ICC_CURR, &v)) {
        wr(REG_ICC_CURR, (uint8_t)((v & 0xE0) | 11));
    }
    if (rd(REG_PRECHG_CURR, &v)) {
        wr(REG_PRECHG_CURR, (uint8_t)((v & 0xF0) | 4));
    }
    if (rd(REG_TERM_CURR, &v)) {
        wr(REG_TERM_CURR, (uint8_t)((v & 0xF0) | 4));
    }

    /* PWR key: ONLEVEL=128ms (00), IRQLEVEL=2.0s (10 -> 0x08); enable short/long/key-down IRQs */
    if (rd(REG_PWRKEY_CFG, &v)) {
        wr(REG_PWRKEY_CFG, (uint8_t)((v & ~0x0F) | 0x08));
    }
    if (rd(REG_IRQ_EN1, &v)) {
        wr(REG_IRQ_EN1, (uint8_t)(v | 0x0E));
    }
    wr(REG_IRQ_ST0, 0xFF);
    wr(REG_IRQ_ST1, 0xFF);
    wr(REG_IRQ_ST2, 0xFF);

    ESP_LOGI(TAG, "AXP2101 PMU ready (PWR long-press=2s)");
    return true;
}

battery_status_t pmu_axp2101_read_battery(int64_t now_us) {
    if (!s_dev) return s_cached_bat;
    if (now_us - s_last_bat_us < BAT_CACHE_US) {
        return s_cached_bat;
    }
    s_last_bat_us = now_us;

    uint8_t st1 = 0, st2 = 0, pct = 0;
    if (rd(REG_STATUS1, &st1) && rd(REG_STATUS2, &st2) && rd(REG_BAT_PERCENT, &pct)
        && (st1 & 0x08) && pct <= 100) {
        s_cached_bat.valid = true;
        s_cached_bat.percent = pct;
        s_cached_bat.charging = ((st2 >> 5) & 0x07) == 0x01;
        s_cached_bat.vbus_good = (st1 & 0x20) != 0;
    } else {
        s_cached_bat.valid = false;
    }
    return s_cached_bat;
}

pwr_key_event_t pmu_axp2101_poll_pwr_key(int64_t now_us) {
    if (!s_dev) return PWR_KEY_NONE;

    uint8_t st = 0, again = 0;
    if (!rd(REG_IRQ_ST1, &st) || !(st & 0x0E)) {
        return PWR_KEY_NONE;
    }
    if ((st & 0x0C) && (!rd(REG_IRQ_ST1, &again) || (again & 0x0E) != (st & 0x0E))) {
        return PWR_KEY_NONE;
    }
    wr(REG_IRQ_ST1, (uint8_t)(st & 0x0E));

    if (st & 0x02) {
        s_key_down_us = now_us;
    }
    if (!(st & 0x0C)) {
        return PWR_KEY_NONE;
    }
    if (now_us - s_key_down_us >= KEY_EDGE_WINDOW_US) {
        return PWR_KEY_NONE;
    }
    return (st & 0x04) ? PWR_KEY_LONG : PWR_KEY_SHORT;
}

bool pmu_axp2101_poweroff(void) {
    uint8_t v = 0;
    if (!rd(REG_COMMON_CFG, &v)) return false;
    return wr(REG_COMMON_CFG, (uint8_t)(v | 0x01));
}
