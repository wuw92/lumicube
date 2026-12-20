#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "board_pins.h"
#include "display_co5300.h"
#include "pmu_axp2101.h"
#include "touch_cst9220.h"
#include "imu_qmi8658.h"
#include "rtc_pcf85063.h"
#include "audio_sfx.h"
#include "buttons.h"

typedef struct {
    bool has_display;
    bool has_pmu;
    bool has_touch;
    bool has_imu;
    bool has_rtc;
    bool has_audio;
} board_caps_t;

board_caps_t board_hal_init(prism_mode_t initial_mode, uint8_t initial_brightness);
