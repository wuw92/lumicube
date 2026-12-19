#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "driver/i2c_master.h"

typedef enum {
    TOUCH_GESTURE_NONE = 0,
    TOUCH_GESTURE_TAP,
    TOUCH_GESTURE_SWIPE_LEFT,
    TOUCH_GESTURE_SWIPE_RIGHT,
} touch_gesture_t;

typedef struct {
    touch_gesture_t gesture;
    int x;
    int y;
} touch_event_t;

bool touch_cst9220_init(i2c_master_bus_handle_t bus);
touch_event_t touch_cst9220_poll(bool locked, int64_t now_us);
