#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"

typedef struct {
    bool valid;
    int year;   /* e.g. 2026 */
    int month;  /* 1..12 */
    int day;    /* 1..31 */
    int hour;   /* 0..23 */
    int minute; /* 0..59 */
    int second; /* 0..59 */
} rtc_time_t;

bool rtc_pcf85063_init(i2c_master_bus_handle_t bus);
rtc_time_t rtc_pcf85063_read(int64_t now_us);
bool rtc_pcf85063_set_time(int year, int month, int day, int hour, int minute, int second);
