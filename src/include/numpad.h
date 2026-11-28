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
#pragma once

/* Numeric keypad pinned to output A: the keypad keys and Right Ctrl always
 * reach PC A (the computer that drives B through COM injection), whatever the
 * active output. They form the "command zone" on the right of the keyboard;
 * the rest of the keyboard stays natural on the active output.
 * Pure and free of pico-sdk / TinyUSB dependencies so it can be unit-tested
 * on the host (see tests/). Routing itself lives in keyboard.c (send_key). */

#include <stdbool.h>
#include <stdint.h>

#define NUMPAD_KEYS 6 /* keycodes in a boot keyboard report */

/* Right Ctrl bit of the HID modifier byte: part of the command zone. */
#define NUMPAD_MOD_RIGHTCTRL 0x10

/* Minimal view of a keyboard report, decoupled from the TinyUSB type. */
typedef struct {
    uint8_t modifier;
    uint8_t keycode[NUMPAD_KEYS];
} numpad_report_t;

/* True for a key of the numeric keypad: Num Lock, / * - +, Enter, 0-9, the
 * decimal point, and the rarer keypad = and , found on some layouts. */
bool numpad_is_key(uint8_t key);

/* Splits a report in two:
 *  - pinned: the keypad keys, plus Right Ctrl (always, alone or not: Right
 *    Ctrl + keypad 1 is a shortcut on A);
 *  - rest:   every other key, plus every other modifier (Left Ctrl, Shift, Alt,
 *    AltGr, GUI): the left part of the keyboard stays untouched on B and never
 *    presses anything on A.
 * Keys keep their relative order; unused slots are zero. `in` may alias an output. */
void numpad_split(const numpad_report_t *in, numpad_report_t *pinned, numpad_report_t *rest);

/* What has been sent to each PC so far while output B is active. Zero it
 * (numpad_route_reset) whenever both PCs get a release from elsewhere (output
 * switch) or the setting changes. */
typedef struct {
    bool            down_on_a; /* A holds a pinned key: its release must reach A */
    bool            rest_sent; /* last_rest is what B currently holds from us */
    numpad_report_t last_rest;
} numpad_route_t;

void numpad_route_reset(numpad_route_t *route);

/* One routing step while output B is active: splits `in` (see numpad_split).
 *  - *send_a: `pinned` must go to A, i.e. a keypad key or Right Ctrl is held,
 *    or was held on A until now (one last report releases it there). Typing on
 *    B alone never sends anything to A.
 *  - *send_b: `rest` must go to B, i.e. it differs from what B got last. A
 *    keypad-only event then doesn't overwrite B's state (which COM injection
 *    from A shares: an injected key_down would otherwise be released early). */
void numpad_route(const numpad_report_t *in, numpad_route_t *route, numpad_report_t *pinned,
                  numpad_report_t *rest, bool *send_a, bool *send_b);
