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

/* One routing step while output B is active: splits `in` (see numpad_split) and
 * returns true when `pinned` must be sent to A, i.e. a keypad key or Right
 * Ctrl is held, or was held on A until now (one last report releases it there). `down_on_a`
 * tracks that across reports; reset it to false whenever A gets a release
 * from elsewhere (output switch). Typing on B alone never sends anything to A. */
bool numpad_route(const numpad_report_t *in, bool *down_on_a, numpad_report_t *pinned,
                  numpad_report_t *rest);
