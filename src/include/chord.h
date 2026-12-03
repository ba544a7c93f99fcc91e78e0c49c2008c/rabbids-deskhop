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

/* Pure, hardware-independent state machine for switching outputs with the
 * mouse: a DOUBLE left+right chord (both buttons pressed together, twice in a
 * row) toggles the output. Modelled on libinput's middle-button emulation:
 *
 *  - when left or right goes down alone (no other button held), that press is
 *    withheld for up to `chord_window_ms`; if the other button joins within
 *    the window it is a chord, otherwise the press is released to the PC
 *    unchanged (immediately when the button comes back up first, so a plain
 *    click is only shifted, never lengthened);
 *  - a chord is swallowed entirely (neither PC ever sees those two buttons)
 *    until both buttons are up again;
 *  - a second chord starting within `double_window_ms` of the end of the
 *    first one switches the output, on release (nothing stays held on either
 *    PC). A lone chord does nothing: no false positive from a stray chord;
 *  - movement and the other buttons are never delayed; a chord started while
 *    another button is held (drag) is not recognised;
 *  - the pointer moving more than `move_flush` counts while a press is withheld
 *    flushes that press BEFORE the movement (a fast drag starts where the
 *    button went down; chords are made with a still mouse).
 *
 * Kept free of pico-sdk / TinyUSB so it can be unit-tested on the host. */

#include <stdbool.h>
#include <stdint.h>

#define CHORD_BTN_LEFT  0x01
#define CHORD_BTN_RIGHT 0x02
#define CHORD_BTN_LR    (CHORD_BTN_LEFT | CHORD_BTN_RIGHT)

enum {
    CHORD_IDLE = 0, /* nothing withheld */
    CHORD_PENDING,  /* one of left/right withheld, waiting for the other */
    CHORD_HELD,     /* chord recognised, both swallowed until released */
};

typedef enum {
    CHORD_PASS = 0,  /* forward `out` (after `pre` if has_pre) */
    CHORD_SWITCH,    /* forward `out`, then toggle the output */
} chord_result_t;

typedef struct {
    uint8_t  state;          /* one of CHORD_* */
    uint8_t  pending;        /* the withheld button (CHORD_PENDING) */
    uint8_t  raw;            /* last raw buttons seen */
    bool     armed;          /* a first chord ended: a second one switches */
    uint64_t t_pending_us;   /* when the withheld button went down */
    uint64_t t_chord_end_us; /* when the first chord was released */
    uint32_t moved;          /* |dx|+|dy| accumulated while pending */
} chord_state_t;

typedef struct {
    bool     enabled;
    uint32_t chord_window_ms;  /* max gap between the two presses of a chord */
    uint32_t double_window_ms; /* max gap between the end of chord 1 and chord 2 */
    uint32_t move_flush;       /* movement (counts) that flushes a withheld press */
} chord_cfg_t;

/* Output of one step: buttons to forward with this report. When a withheld
   press must be replayed first, `has_pre` asks for a buttons-only report
   `pre` sent BEFORE this report (and its movement). */
typedef struct {
    uint8_t out;
    bool    has_pre;
    uint8_t pre;
} chord_out_t;

/* One mouse report with raw `buttons` and its movement (dx, dy). */
chord_result_t chord_process(chord_state_t *s, const chord_cfg_t *cfg, uint8_t buttons,
                             int32_t dx, int32_t dy, uint64_t now_us, chord_out_t *o);

/* Periodic call (no report needed): releases a withheld press whose window
   expired. Returns true if a report with `o->out` must be sent. */
bool chord_tick(chord_state_t *s, const chord_cfg_t *cfg, uint64_t now_us, chord_out_t *o);
