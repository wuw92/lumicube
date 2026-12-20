#include "buttons.h"
#include "board_pins.h"
#include "driver/gpio.h"
#include <stdbool.h>

#define DEBOUNCE_US       25000
#define DOUBLE_CLICK_US   320000   /* 0.32 s */
#define KEY3_LONG_US      1000000  /* 1.0 s */
#define BOOT_LONG_US      1500000  /* 1.5 s */

typedef struct {
    int gpio;
    int64_t long_us;
    button_event_t ev_short;
    button_event_t ev_double;
    button_event_t ev_long;
    bool raw_prev;
    bool stable_down;
    bool long_fired;
    bool pending_short;
    int64_t raw_change_us;
    int64_t press_start_us;
    int64_t first_release_us;
} btn_state_t;

static btn_state_t s_btns[2] = {
    {
        .gpio = PIN_BTN_KEY3,
        .long_us = KEY3_LONG_US,
        .ev_short = BTN_EV_KEY3_SHORT,
        .ev_double = BTN_EV_KEY3_DOUBLE,
        .ev_long = BTN_EV_KEY3_LONG,
    },
    {
        .gpio = PIN_BTN_BOOT,
        .long_us = BOOT_LONG_US,
        .ev_short = BTN_EV_BOOT_SHORT,
        .ev_double = BTN_EV_NONE,
        .ev_long = BTN_EV_BOOT_LONG,
    },
};

void buttons_init(void) {
    gpio_config_t cfg = {
        .pin_bit_mask = (1ULL << PIN_BTN_KEY3) | (1ULL << PIN_BTN_BOOT),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
}

static button_event_t poll_one(btn_state_t *b, int64_t now_us) {
    bool raw_down = (gpio_get_level(b->gpio) == 0);
    if (raw_down != b->raw_prev) {
        b->raw_prev = raw_down;
        b->raw_change_us = now_us;
    }

    if ((now_us - b->raw_change_us) >= DEBOUNCE_US && raw_down != b->stable_down) {
        b->stable_down = raw_down;
        if (b->stable_down) {
            b->press_start_us = now_us;
            b->long_fired = false;
        } else if (!b->long_fired) {
            if (b->ev_double != BTN_EV_NONE) {
                if (b->pending_short && (now_us - b->first_release_us) <= DOUBLE_CLICK_US) {
                    b->pending_short = false;
                    return b->ev_double;
                }
                b->pending_short = true;
                b->first_release_us = now_us;
            } else {
                return b->ev_short;
            }
        }
    }

    if (b->pending_short && !b->stable_down && (now_us - b->first_release_us) > DOUBLE_CLICK_US) {
        b->pending_short = false;
        return b->ev_short;
    }

    if (b->stable_down && !b->long_fired && (now_us - b->press_start_us) >= b->long_us) {
        b->long_fired = true;
        b->pending_short = false;
        return b->ev_long;
    }

    return BTN_EV_NONE;
}

button_event_t buttons_poll(int64_t now_us) {
    for (int i = 0; i < 2; i++) {
        button_event_t ev = poll_one(&s_btns[i], now_us);
        if (ev != BTN_EV_NONE) return ev;
    }
    return BTN_EV_NONE;
}
