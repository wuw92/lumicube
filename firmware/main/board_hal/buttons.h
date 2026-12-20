#pragma once

#include <stdint.h>

typedef enum {
    BTN_EV_NONE = 0,
    BTN_EV_KEY3_SHORT,
    BTN_EV_KEY3_LONG,
    BTN_EV_BOOT_SHORT,
    BTN_EV_BOOT_LONG,
    BTN_EV_PWR_SHORT,
} button_event_t;

void buttons_init(void);
button_event_t buttons_poll(void);
