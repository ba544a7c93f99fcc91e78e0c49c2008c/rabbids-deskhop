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

/* Key routing rules (key_routing.conf, see KEY_ROUTING.md): some keys always go
 * to a given PC, whatever the active output. By default the numeric keypad and
 * Right Ctrl always reach PC A (the computer that drives B through COM
 * injection), a "command zone" on the right of the keyboard.
 *
 * Pure and free of pico-sdk / TinyUSB dependencies so it can be unit-tested on
 * the host (see tests/): the rules are passed in. Routing itself lives in
 * keyboard.c (send_key). */

#include <stdbool.h>
#include <stdint.h>

#define ROUTE_KEYS 6 /* keycodes in a boot keyboard report */

/* Minimal view of a keyboard report, decoupled from the TinyUSB type. */
typedef struct {
    uint8_t modifier;
    uint8_t keycode[ROUTE_KEYS];
} route_report_t;

/* Keys and modifiers pinned to each output (index 0 = A, 1 = B). keys is a
 * bitmap of HID usage IDs (bit k of byte k/8). Built from key_routing.conf. */
typedef struct {
    uint8_t keys[2][32];
    uint8_t mods[2];
} route_rules_t;

/* True if `key` is pinned to `output`. */
bool route_key_pinned(const route_rules_t *rules, uint8_t output, uint8_t key);

/* True if anything (key or modifier) is pinned to `output`. */
bool route_rules_any(const route_rules_t *rules, uint8_t output);

/* Strict routing for reports that don't come from the keyboard (COM
 * injection): true if a report holding `modifier` and `key` (0 = none) may be
 * sent to `output`, i.e. none of it is pinned to the other output. */
bool route_allowed(const route_rules_t *rules, uint8_t output, uint8_t modifier, uint8_t key);

/* Splits a report while the OTHER output (`away`) is not the active one:
 *  - to_away: the keys and modifiers pinned to `away` (Right Ctrl + keypad 1 is
 *    a shortcut on A while B is active);
 *  - rest:    everything else, for the active output. Modifiers that aren't
 *    pinned stay there, even held with a pinned key: the rest of the keyboard
 *    never presses anything on the other PC.
 * Keys keep their relative order; unused slots are zero. `in` may alias an output. */
void route_split(const route_report_t *in, const route_rules_t *rules, uint8_t away,
                 route_report_t *to_away, route_report_t *rest);

/* A board's PC share of the keyboards plugged into that board: `rest` when the
 * board's PC is the active output, otherwise only the keys pinned to it. Used
 * by the board that receives a report over UART, so its own keyboards never
 * leak keys reserved to the other PC into it, whichever output is active. */
void route_local_share(const route_report_t *local, const route_rules_t *rules,
                       uint8_t active_output, uint8_t board_output, route_report_t *share);

/* What the split has sent to each PC so far. Zero it (route_state_reset)
 * whenever both PCs get a release from elsewhere (output switch) or the rules
 * are toggled. */
typedef struct {
    bool           away_down; /* the away PC holds a pinned key: its release must reach it */
    bool           rest_sent; /* last_rest is what the active PC currently holds from us */
    route_report_t last_rest;
} route_state_t;

void route_state_reset(route_state_t *state);

/* One routing step (see route_split):
 *  - *send_away: `to_away` must go to the away PC, i.e. a pinned key is held,
 *    or was until now (one last report releases it there). Typing the rest
 *    never sends anything to the away PC.
 *  - *send_rest: `rest` must go to the active PC, i.e. it changed since last
 *    sent. A pinned-only event then doesn't overwrite the active PC's state
 *    (which COM injection shares: an injected key_down would be released). */
void route_step(const route_report_t *in, const route_rules_t *rules, uint8_t away,
                route_state_t *state, route_report_t *to_away, route_report_t *rest,
                bool *send_away, bool *send_rest);
