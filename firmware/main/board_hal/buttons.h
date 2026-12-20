#pragma once

#include <stdint.h>

typedef enum {
    BTN_EV_NONE = 0,
    BTN_EV_KEY3_SHORT,
    BTN_EV_KEY3_DOUBLE,  /* double-click within 320ms */
    BTN_EV_KEY3_LONG,    /* 1.0s */
    BTN_EV_BOOT_SHORT,
    BTN_EV_BOOT_LONG,    /* 1.5s */
} button_event_t;

void buttons_init(void);
button_event_t buttons_poll(int64_t now_us);
