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

/* Human-like timing and mouse paths for COM-port injection (rabbids STORY-52).
 * Models and parameters come from remote-hid (firmware/lib/rhcore: human_timing,
 * human_typing, mouse_human, human_gap; REQ-HUM-*). Pure C, no pico-sdk, so it
 * is unit-tested on the host (tests/test_humanize.c). The executor
 * (inject_exec.c) decides when to call it: with humanize off nothing here runs
 * and the output is the historical fixed-cadence one. */

#include <stdbool.h>
#include <stdint.h>

/* --- random --------------------------------------------------------------- */

typedef struct {
    uint32_t s;
} hz_rng_t;

void     hz_seed(hz_rng_t *r, uint32_t seed); /* seed 0 is remapped */
uint32_t hz_next(hz_rng_t *r);
float    hz_uniform(hz_rng_t *r, float lo, float hi);
float    hz_normal(hz_rng_t *r);                 /* N(0,1) */
/* Lognormal with the given median and sigma, clamped to [lo, hi]. */
float    hz_lognormal(hz_rng_t *r, float median, float sigma, float lo, float hi);

/* --- keyboard ------------------------------------------------------------- */

/* Press-to-release duration of one key (95 +/- 25 ms, 40..220). */
uint32_t hz_key_hold_ms(hz_rng_t *r);

/* Press-to-press interval between two consecutive typed keys: lognormal
   (median 150 ms, sigma 0.30, 30..2500) weighted by the physical distance and
   finger/hand relation of the two keys (US QWERTY), plus pauses after a space
   (60..200 ms), after punctuation (120..400 ms) and a rare thinking pause
   (1.5 %, 400..1100 ms). prev_kc = 0 means no previous key. prev_char is the
   character just typed (0 if none). */
uint32_t hz_interkey_ms(hz_rng_t *r, uint8_t prev_kc, uint8_t kc, char prev_char);

/* Modifier lead (modifier down -> key down, 30..90 ms) and lag (key up ->
   modifier up, 20..70 ms) for chords. */
uint32_t hz_mod_lead_ms(hz_rng_t *r);
uint32_t hz_mod_lag_ms(hz_rng_t *r);

/* Gap before an action: 40..160 ms on the same device, 150..450 ms when
   switching between keyboard and mouse. */
uint32_t hz_action_gap_ms(hz_rng_t *r, bool device_switch);

/* --- mouse ---------------------------------------------------------------- */

#define HZ_BTN_LEFT   0x01
#define HZ_BTN_RIGHT  0x02
#define HZ_BTN_MIDDLE 0x04

/* Button press duration, lognormal per button (L 85, R 105, M 120 ms; 48..300). */
uint32_t hz_click_hold_ms(hz_rng_t *r, uint8_t buttons);
/* Release -> next press within a multi-click (80..160 ms). */
uint32_t hz_click_gap_ms(hz_rng_t *r);

/* Fitts-like movement time for a distance in pixels: 90 + 140*log2(d/20 + 1)
   ms, +/- 13 %. */
uint32_t hz_fitts_ms(hz_rng_t *r, float dist);

#define HZ_TICK_MS    8 /* report period while moving (125 Hz, a common mouse rate) */
#define HZ_MAX_SEGS   3 /* primary + up to two corrections */

typedef struct {
    float    x0, y0, x1, y1, x2, y2, x3, y3; /* cubic Bezier control points */
    uint32_t dur_ms;                         /* movement time of the segment */
    uint32_t pause_ms;                       /* still time before it starts (reaction / correction latency) */
    bool     min_jerk;                       /* corrections: minimum-jerk profile instead of lognormal */
    float    mu, sigma, norm;                /* lognormal velocity profile (primary segment) */
} hz_seg_t;

/* A planned relative move, consumed tick by tick. The sum of all emitted
   deltas is exactly (dx, dy): tremor and rounding never accumulate. */
typedef struct {
    hz_seg_t seg[HZ_MAX_SEGS];
    uint8_t  nseg, cur;
    uint32_t t_ms;        /* time spent in the current segment (after its pause) */
    bool     in_pause;
    int32_t  dx, dy;      /* requested total */
    int32_t  ex, ey;      /* emitted so far */
    float    trem_amp, trem_f1, trem_f2, trem_p1, trem_p2, trem_ang;
    uint32_t total_ms;    /* elapsed since the start (tremor phase) */
} hz_path_t;

/* Plan a human-like relative move of (dx, dy) pixels: Fitts duration, curved
   Bezier path with a lognormal velocity profile (peak near 40 %), a primary
   sub-movement landing at ~94 % (15 % overshoot for > 300 px) then a
   minimum-jerk correction after 70..220 ms (10 % a second one), and an 8..12 Hz
   physiological tremor that fades to zero at each segment end. */
void hz_path_plan(hz_path_t *p, hz_rng_t *r, int32_t dx, int32_t dy);

/* Next tick: writes the relative delta to emit now (may be 0,0 during a pause)
   and how long to wait before the following tick. Returns false once the move
   is complete (nothing written). */
bool hz_path_next(hz_path_t *p, int16_t *ox, int16_t *oy, uint32_t *wait_ms);

/* Wheel: notches are sent one by one in bursts of 3..6 (40 ms median between
   notches, 15..120), with a 120..300 ms pause between bursts. */
typedef struct {
    int16_t  left;     /* remaining signed notches */
    uint8_t  in_burst; /* notches left in the current burst */
} hz_wheel_t;

void hz_wheel_plan(hz_wheel_t *w, hz_rng_t *r, int16_t notches);
bool hz_wheel_next(hz_wheel_t *w, hz_rng_t *r, int8_t *out, uint32_t *wait_ms);
