#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "board_pins.h"

bool display_co5300_init(prism_mode_t initial_mode);
void display_co5300_set_prism_mode(prism_mode_t mode);
void display_co5300_set_brightness(uint8_t level);
void display_co5300_flush(const uint16_t *fb);
void display_co5300_sleep(void);
void display_co5300_wake(void);
bool display_co5300_is_asleep(void);
