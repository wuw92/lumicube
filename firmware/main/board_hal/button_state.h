#pragma once

#include <stdbool.h>
#include "buttons.h"

typedef enum { KEY3, BOOT } button_id_t;

typedef struct {
    bool raw_down, down, long_fired;
    int64_t changed_us, pressed_us;
} button_state_t;

static inline button_event_t button_sample(button_state_t *s, button_id_t key,
                                           bool down, int64_t now_us) {
    if (down != s->raw_down) {
        s->raw_down = down;
        s->changed_us = now_us;
    }
    if (down != s->down && now_us - s->changed_us >= 20000) {
        s->down = down;
        if (down) {
            s->pressed_us = s->changed_us;
            s->long_fired = false;
        } else if (!s->long_fired) {
            return key == KEY3 ? BTN_EV_KEY3_SHORT : BTN_EV_BOOT_SHORT;
        }
    }
    /* Release debounce must not turn a just-short press into a hold. */
    int64_t held_us = (down ? now_us : s->changed_us) - s->pressed_us;
    if (s->down && !s->long_fired && held_us >= (key == KEY3 ? 800000 : 1500000)) {
        s->long_fired = true;
        return key == KEY3 ? BTN_EV_KEY3_LONG : BTN_EV_BOOT_LONG;
    }
    return BTN_EV_NONE;
}
