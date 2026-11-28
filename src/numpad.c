/*
 * This file is part of DeskHop (https://github.com/hrvach/deskhop).
 * Copyright (c) 2025 Hrvoje Cavrak
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3.
 *
 * See the file LICENSE for the full license text.
 */

#include <string.h>

#include "numpad.h"

/* HID usage IDs (Keyboard/Keypad page), spelled out to stay TinyUSB-free. */
#define KP_NUM_LOCK  0x53 /* first of the contiguous keypad block ...           */
#define KP_PERIOD    0x63 /* ... last: / * - + Enter 1-9 0 . sit in between     */
#define KP_EQUAL     0x67
#define KP_COMMA     0x85
#define KP_EQUAL_400 0x86 /* "Keypad Equal Sign" (AS/400 keyboards) */

bool numpad_is_key(uint8_t key) {
    if (key >= KP_NUM_LOCK && key <= KP_PERIOD)
        return true;

    return key == KP_EQUAL || key == KP_COMMA || key == KP_EQUAL_400;
}

void numpad_split(const numpad_report_t *in, numpad_report_t *pinned, numpad_report_t *rest) {
    numpad_report_t p = {0}, r = {0};
    int np = 0, nr = 0;

    for (int i = 0; i < NUMPAD_KEYS; i++) {
        uint8_t key = in->keycode[i];

        if (key == 0)
            continue;

        if (numpad_is_key(key))
            p.keycode[np++] = key;
        else
            r.keycode[nr++] = key;
    }

    /* Right Ctrl belongs to the command zone, every other modifier to B. */
    p.modifier = in->modifier & NUMPAD_MOD_RIGHTCTRL;
    r.modifier = in->modifier & (uint8_t)~NUMPAD_MOD_RIGHTCTRL;

    /* Written last so that `in` may alias `pinned` or `rest`. */
    *pinned = p;
    *rest   = r;
}

bool numpad_route(const numpad_report_t *in, bool *down_on_a, numpad_report_t *pinned,
                  numpad_report_t *rest) {
    numpad_split(in, pinned, rest);

    bool pinned_down = pinned->keycode[0] != 0 || pinned->modifier != 0;
    bool send_to_a   = pinned_down || *down_on_a;

    *down_on_a = pinned_down;
    return send_to_a;
}
