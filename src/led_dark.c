/*
 * This file is part of DeskHop (https://github.com/hrvach/deskhop).
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3.
 *
 * See the file LICENSE for the full license text.
 */
#include "led_dark.h"

bool led_dark_step(led_dark_t *d, uint32_t now_ms, uint32_t last_input_ms, uint32_t timeout_ms) {
    if (timeout_ms == 0) {
        d->dark = false;
    } else if (d->dark) {
        /* only new input ends it (not the elapsed time wrapping around) */
        if (last_input_ms != d->ref_ms)
            d->dark = false;
    } else if (now_ms - last_input_ms > timeout_ms) {
        d->dark   = true;
        d->ref_ms = last_input_ms;
    }
    return d->dark;
}
