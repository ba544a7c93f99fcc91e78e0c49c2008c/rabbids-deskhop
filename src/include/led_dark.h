/*
 * This file is part of DeskHop (https://github.com/hrvach/deskhop).
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3.
 *
 * See the file LICENSE for the full license text.
 */
#pragma once

/* "Dark room": after a long time without a human touching the keyboard or the
 * mouse (on either board), the onboard LEDs stay off so they don't light up
 * the room. The device keeps working normally (it is not a sleep mode); the
 * next real keypress or mouse report lights them again.
 *
 * Pure and hardware-independent (host unit-tested). Times are in ms on a
 * free-running 32-bit counter: the latch makes a dark period of any length
 * (even past the counter wrap, ~49.7 days) end only on new input. */

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    bool     dark;    /* LEDs forced off */
    uint32_t ref_ms;  /* last_input_ms seen when going dark */
} led_dark_t;

/* One step: `last_input_ms` is when a human last touched an input device.
   `timeout_ms` == 0 disables the feature. Returns the new dark state. */
bool led_dark_step(led_dark_t *d, uint32_t now_ms, uint32_t last_input_ms, uint32_t timeout_ms);
