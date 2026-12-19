#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"

typedef struct {
    bool valid;
    uint8_t percent;
    bool charging;
    bool vbus_good;
} battery_status_t;

typedef enum {
    PWR_KEY_NONE  = 0,
    PWR_KEY_SHORT = 1,
    PWR_KEY_LONG  = 2,
} pwr_key_event_t;

bool pmu_axp2101_init(i2c_master_bus_handle_t bus);
battery_status_t pmu_axp2101_read_battery(int64_t now_us);
pwr_key_event_t pmu_axp2101_poll_pwr_key(int64_t now_us);
bool pmu_axp2101_poweroff(void);
