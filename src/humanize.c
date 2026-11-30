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

/* Human-like timing and mouse paths (see humanize.h). Parameters follow
 * remote-hid (firmware/lib/rhcore/src: human_timing.h, human_typing.cpp,
 * mouse_human.cpp, human_gap.h). Pure C: host-tested in tests/test_humanize.c. */

#include "humanize.h"

#include <math.h>
#include <stddef.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* --- random ---------------------------------------------------------------- */

void hz_seed(hz_rng_t *r, uint32_t seed) {
    r->s = seed ? seed : 0x9E3779B9u;
}

/* xorshift32: tiny, fast, plenty for timing jitter (not for secrets). */
uint32_t hz_next(hz_rng_t *r) {
    uint32_t x = r->s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    r->s = x;
    return x;
}

float hz_uniform(hz_rng_t *r, float lo, float hi) {
    /* 24 random bits -> [0, 1) */
    float u = (float)(hz_next(r) >> 8) * (1.0f / 16777216.0f);
    return lo + (hi - lo) * u;
}

float hz_normal(hz_rng_t *r) {
    /* Box-Muller; u1 in (0, 1] so logf never sees 0 */
    float u1 = 1.0f - hz_uniform(r, 0.0f, 1.0f);
    float u2 = hz_uniform(r, 0.0f, 1.0f);
    return sqrtf(-2.0f * logf(u1)) * cosf(2.0f * (float)M_PI * u2);
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

float hz_lognormal(hz_rng_t *r, float median, float sigma, float lo, float hi) {
    return clampf(median * expf(sigma * hz_normal(r)), lo, hi);
}

static uint32_t ms(float v) {
    return v <= 0.0f ? 0u : (uint32_t)(v + 0.5f);
}

/* --- keyboard -------------------------------------------------------------- */

/* US QWERTY geometry in key units (row stagger included) and the touch-typing
   finger: 0..3 left pinky..index, 4..7 right index..pinky, 8 thumb. */
typedef struct {
    uint8_t kc;
    float   x, y;
    uint8_t finger;
} key_geo_t;

static const key_geo_t KEY_GEO[] = {
    /* digits row */
    {0x35, 0.0f, 0, 0}, {0x1E, 1.0f, 0, 0}, {0x1F, 2.0f, 0, 1}, {0x20, 3.0f, 0, 2},
    {0x21, 4.0f, 0, 3}, {0x22, 5.0f, 0, 3}, {0x23, 6.0f, 0, 4}, {0x24, 7.0f, 0, 4},
    {0x25, 8.0f, 0, 5}, {0x26, 9.0f, 0, 6}, {0x27, 10.0f, 0, 7}, {0x2D, 11.0f, 0, 7},
    {0x2E, 12.0f, 0, 7}, {0x2A, 13.5f, 0, 7},
    /* top row */
    {0x2B, 0.5f, 1, 0}, {0x14, 1.5f, 1, 0}, {0x1A, 2.5f, 1, 1}, {0x08, 3.5f, 1, 2},
    {0x15, 4.5f, 1, 3}, {0x17, 5.5f, 1, 3}, {0x1C, 6.5f, 1, 4}, {0x18, 7.5f, 1, 4},
    {0x0C, 8.5f, 1, 5}, {0x12, 9.5f, 1, 6}, {0x13, 10.5f, 1, 7}, {0x2F, 11.5f, 1, 7},
    {0x30, 12.5f, 1, 7}, {0x31, 13.5f, 1, 7},
    /* home row */
    {0x04, 1.75f, 2, 0}, {0x16, 2.75f, 2, 1}, {0x07, 3.75f, 2, 2}, {0x09, 4.75f, 2, 3},
    {0x0A, 5.75f, 2, 3}, {0x0B, 6.75f, 2, 4}, {0x0D, 7.75f, 2, 4}, {0x0E, 8.75f, 2, 5},
    {0x0F, 9.75f, 2, 6}, {0x33, 10.75f, 2, 7}, {0x34, 11.75f, 2, 7}, {0x28, 13.0f, 2, 7},
    /* bottom row */
    {0x1D, 2.25f, 3, 0}, {0x1B, 3.25f, 3, 1}, {0x06, 4.25f, 3, 2}, {0x19, 5.25f, 3, 3},
    {0x05, 6.25f, 3, 3}, {0x11, 7.25f, 3, 4}, {0x10, 8.25f, 3, 4}, {0x36, 9.25f, 3, 5},
    {0x37, 10.25f, 3, 6}, {0x38, 11.25f, 3, 7},
    /* space */
    {0x2C, 6.5f, 4, 8},
};

static const key_geo_t *key_geo(uint8_t kc) {
    for (size_t i = 0; i < sizeof(KEY_GEO) / sizeof(KEY_GEO[0]); i++)
        if (KEY_GEO[i].kc == kc)
            return &KEY_GEO[i];
    return NULL;
}

/* Weight of the press-to-press interval from the relation between the keys
   (remote-hid human_typing.cpp): same finger 1.55 + 0.14 d^2, same hand
   1.00 + 0.06 d^1.5, alternate hands 0.80 + 0.02 d. Unknown key: 1.0. */
static float key_pair_weight(uint8_t a, uint8_t b) {
    const key_geo_t *ga = key_geo(a), *gb = key_geo(b);
    if (!ga || !gb)
        return 1.0f;
    float dx = ga->x - gb->x, dy = ga->y - gb->y;
    float d  = sqrtf(dx * dx + dy * dy);
    if (ga->finger == 8 || gb->finger == 8) /* thumb: alternates with both hands */
        return 0.80f + 0.02f * d;
    if (ga->finger == gb->finger)
        return 1.55f + 0.14f * d * d;
    bool left_a = ga->finger < 4, left_b = gb->finger < 4;
    if (left_a == left_b)
        return 1.00f + 0.06f * powf(d, 1.5f);
    return 0.80f + 0.02f * d;
}

uint32_t hz_key_hold_ms(hz_rng_t *r) {
    return ms(clampf(95.0f + 25.0f * hz_normal(r), 40.0f, 220.0f));
}

static bool is_punct(char c) {
    return c == '.' || c == ',' || c == ';' || c == ':' || c == '!' || c == '?';
}

uint32_t hz_interkey_ms(hz_rng_t *r, uint8_t prev_kc, uint8_t kc, char prev_char) {
    float t = hz_lognormal(r, 150.0f, 0.30f, 30.0f, 2500.0f);
    if (prev_kc)
        t *= key_pair_weight(prev_kc, kc);
    if (prev_char == ' ')
        t += hz_uniform(r, 60.0f, 200.0f);
    else if (is_punct(prev_char))
        t += hz_uniform(r, 120.0f, 400.0f);
    if (hz_uniform(r, 0.0f, 1.0f) < 0.015f)
        t += hz_uniform(r, 400.0f, 1100.0f); /* thinking */
    return ms(clampf(t, 30.0f, 2500.0f));
}

uint32_t hz_mod_lead_ms(hz_rng_t *r) {
    return ms(hz_uniform(r, 30.0f, 90.0f));
}

uint32_t hz_mod_lag_ms(hz_rng_t *r) {
    return ms(hz_uniform(r, 20.0f, 70.0f));
}

uint32_t hz_action_gap_ms(hz_rng_t *r, bool device_switch) {
    return device_switch ? ms(hz_uniform(r, 150.0f, 450.0f)) : ms(hz_uniform(r, 40.0f, 160.0f));
}

/* --- mouse ----------------------------------------------------------------- */

uint32_t hz_click_hold_ms(hz_rng_t *r, uint8_t buttons) {
    float median = (buttons & HZ_BTN_MIDDLE) ? 120.0f : (buttons & HZ_BTN_RIGHT) ? 105.0f : 85.0f;
    return ms(hz_lognormal(r, median, 0.25f, 48.0f, 300.0f));
}

uint32_t hz_click_gap_ms(hz_rng_t *r) {
    return ms(hz_uniform(r, 80.0f, 160.0f));
}

uint32_t hz_fitts_ms(hz_rng_t *r, float dist) {
    float t = 90.0f + 140.0f * log2f(dist / 20.0f + 1.0f);
    return ms(t * hz_uniform(r, 0.87f, 1.13f));
}

static float phi(float z) {
    return 0.5f * (1.0f + erff(z / sqrtf(2.0f)));
}

/* Progress 0..1 along a segment at normalized time tau 0..1. */
static float seg_progress(const hz_seg_t *s, float tau) {
    if (tau >= 1.0f)
        return 1.0f;
    if (tau <= 0.0f)
        return 0.0f;
    if (s->min_jerk)
        return tau * tau * tau * (10.0f + tau * (-15.0f + 6.0f * tau));
    /* lognormal velocity: progress = its CDF, renormalized so tau = 1 gives 1 */
    return phi((logf(tau) - s->mu) / s->sigma) / s->norm;
}

static void bezier(const hz_seg_t *s, float u, float *x, float *y) {
    float v = 1.0f - u;
    float a = v * v * v, b = 3.0f * v * v * u, c = 3.0f * v * u * u, d = u * u * u;
    *x = a * s->x0 + b * s->x1 + c * s->x2 + d * s->x3;
    *y = a * s->y0 + b * s->y1 + c * s->y2 + d * s->y3;
}

/* Straight segment (corrections), control points at 1/3 and 2/3. */
static void seg_line(hz_seg_t *s, float x0, float y0, float x3, float y3) {
    s->x0 = x0;
    s->y0 = y0;
    s->x1 = x0 + (x3 - x0) / 3.0f;
    s->y1 = y0 + (y3 - y0) / 3.0f;
    s->x2 = x0 + 2.0f * (x3 - x0) / 3.0f;
    s->y2 = y0 + 2.0f * (y3 - y0) / 3.0f;
    s->x3 = x3;
    s->y3 = y3;
}

/* Clamp v into the closed interval between 0 and end (either sign). */
static float in_span(float v, float end) {
    return end >= 0.0f ? clampf(v, 0.0f, end) : clampf(v, end, 0.0f);
}

static void add_correction(hz_path_t *p, hz_rng_t *r, float fx, float fy, float tx, float ty) {
    hz_seg_t *s = &p->seg[p->nseg++];
    seg_line(s, fx, fy, tx, ty);
    float e     = hypotf(tx - fx, ty - fy);
    s->min_jerk = true;
    s->dur_ms   = hz_fitts_ms(r, e);
    s->pause_ms = ms(hz_lognormal(r, 120.0f, 0.30f, 70.0f, 220.0f)); /* correction latency */
}

void hz_path_plan(hz_path_t *p, hz_rng_t *r, int32_t dx, int32_t dy) {
    *p = (hz_path_t){.dx = dx, .dy = dy};

    float d = hypotf((float)dx, (float)dy);
    if (d < 0.5f)
        return; /* nothing to move */

    float ux = (float)dx / d, uy = (float)dy / d; /* direction */
    float nx = -uy, ny = ux;                      /* its normal */

    /* Every point of the path stays inside the box spanned by the start and
       the target, and each axis only moves towards the target (enforced again
       tick by tick in hz_path_next). The host clamps the cursor at the screen
       edge: an overshoot or a bulge past it would be lost while the correction
       still "gives it back", so the cursor would end off target (and a big
       move into a corner would no longer reach the corner). Hence no overshoot
       (remote-hid has one, 15 % past 300 px): the primary sub-movement lands
       short, at ~94 %, slightly off the line, then a correction finishes. */
    float a = 1.0f, lat = 0.0f;
    if (d >= 25.0f) {
        a   = clampf(0.94f + 0.03f * hz_normal(r), 0.86f, 0.99f);
        lat = clampf(0.01f * d * hz_normal(r), -0.02f * d, 0.02f * d);
    }
    float px = in_span(a * d * ux + lat * nx, (float)dx);
    float py = in_span(a * d * uy + lat * ny, (float)dy);

    /* Curved path: both inner control points pushed to the same side, kept
       in the box (a Bezier stays in the hull of its control points) */
    float c1 = clampf(0.08f * d * hz_normal(r), -0.15f * d, 0.15f * d);
    float c2 = c1 * hz_uniform(r, 0.3f, 0.9f);
    float k1 = hz_uniform(r, 0.2f, 0.4f), k2 = hz_uniform(r, 0.6f, 0.8f);

    hz_seg_t *s = &p->seg[p->nseg++];
    s->x0 = 0.0f;
    s->y0 = 0.0f;
    s->x1 = in_span(px * k1 + nx * c1, px);
    s->y1 = in_span(py * k1 + ny * c1, py);
    s->x2 = in_span(px * k2 + nx * c2, px);
    s->y2 = in_span(py * k2 + ny * c2, py);
    s->x3 = px;
    s->y3 = py;
    s->dur_ms   = hz_fitts_ms(r, a * d);
    s->pause_ms = 0;
    s->min_jerk = false;
    s->sigma    = hz_uniform(r, 0.20f, 0.40f);
    s->mu       = logf(0.4f) + s->sigma * s->sigma; /* lognormal mode (speed peak) at 40 % */
    s->norm     = phi((0.0f - s->mu) / s->sigma);

    /* Corrections towards the exact target */
    float tx = (float)dx, ty = (float)dy;
    float e  = hypotf(tx - px, ty - py);
    if (e >= 0.5f) {
        if (e >= 4.0f && hz_uniform(r, 0.0f, 1.0f) < 0.10f) {
            /* first correction stops short, a second one lands */
            float k  = hz_uniform(r, 0.6f, 0.9f);
            float mx = px + k * (tx - px), my = py + k * (ty - py);
            add_correction(p, r, px, py, mx, my);
            add_correction(p, r, mx, my, tx, ty);
        } else {
            add_correction(p, r, px, py, tx, ty);
        }
    } else {
        /* already there: make the endpoint exact */
        s->x3 = tx;
        s->y3 = ty;
    }

    /* Physiological tremor, 8..12 Hz, RMS 0.3..0.8 px */
    p->trem_amp = hz_uniform(r, 0.3f, 0.8f);
    p->trem_f1  = hz_uniform(r, 8.0f, 12.0f);
    p->trem_f2  = hz_uniform(r, 8.0f, 12.0f);
    p->trem_p1  = hz_uniform(r, 0.0f, 2.0f * (float)M_PI);
    p->trem_p2  = hz_uniform(r, 0.0f, 2.0f * (float)M_PI);
    p->in_pause = p->seg[0].pause_ms > 0;
}

bool hz_path_next(hz_path_t *p, int16_t *ox, int16_t *oy, uint32_t *wait_ms) {
    if (p->cur >= p->nseg)
        return false;

    hz_seg_t *s = &p->seg[p->cur];

    if (p->in_pause) {
        p->in_pause = false;
        p->total_ms += s->pause_ms;
        *ox      = 0;
        *oy      = 0;
        *wait_ms = s->pause_ms;
        return true;
    }

    p->t_ms += HZ_TICK_MS;
    p->total_ms += HZ_TICK_MS;
    float tau = s->dur_ms ? (float)p->t_ms / (float)s->dur_ms : 1.0f;
    if (tau > 1.0f)
        tau = 1.0f;

    float x, y;
    bezier(s, seg_progress(s, tau), &x, &y);

    /* tremor, faded to zero at both segment ends so the endpoint is exact */
    float env = sinf((float)M_PI * tau);
    float tt  = (float)p->total_ms / 1000.0f;
    x += clampf(p->trem_amp * env * sinf(2.0f * (float)M_PI * p->trem_f1 * tt + p->trem_p1), -2.0f, 2.0f);
    y += clampf(p->trem_amp * env * sinf(2.0f * (float)M_PI * p->trem_f2 * tt + p->trem_p2), -2.0f, 2.0f);

    int32_t ix = (int32_t)lroundf(x), iy = (int32_t)lroundf(y);
    if (tau >= 1.0f) {
        /* segment end: exact control point (the last one is the target) */
        ix = (int32_t)lroundf(s->x3);
        iy = (int32_t)lroundf(s->y3);
        if (p->cur + 1 == p->nseg) {
            ix = p->dx;
            iy = p->dy;
        }
    }

    /* monotone per axis (see hz_path_plan): never back away from the target,
       never past it; an axis with nothing to do stays still */
    ix = p->dx >= 0 ? (ix < p->ex ? p->ex : (ix > p->dx ? p->dx : ix))
                    : (ix > p->ex ? p->ex : (ix < p->dx ? p->dx : ix));
    iy = p->dy >= 0 ? (iy < p->ey ? p->ey : (iy > p->dy ? p->dy : iy))
                    : (iy > p->ey ? p->ey : (iy < p->dy ? p->dy : iy));

    int32_t ddx = ix - p->ex, ddy = iy - p->ey;
    /* the HID report carries int16 deltas */
    if (ddx > 32767) ddx = 32767;
    if (ddx < -32767) ddx = -32767;
    if (ddy > 32767) ddy = 32767;
    if (ddy < -32767) ddy = -32767;
    p->ex += ddx;
    p->ey += ddy;
    *ox      = (int16_t)ddx;
    *oy      = (int16_t)ddy;
    *wait_ms = HZ_TICK_MS;

    if (tau >= 1.0f && p->ex == ix && p->ey == iy) {
        p->cur++;
        p->t_ms = 0;
        if (p->cur < p->nseg)
            p->in_pause = p->seg[p->cur].pause_ms > 0;
    }
    return true;
}

void hz_wheel_plan(hz_wheel_t *w, hz_rng_t *r, int16_t notches) {
    (void)r;
    w->left     = notches;
    w->in_burst = 0;
}

bool hz_wheel_next(hz_wheel_t *w, hz_rng_t *r, int8_t *out, uint32_t *wait_ms) {
    if (w->left == 0)
        return false;
    if (w->in_burst == 0)
        w->in_burst = (uint8_t)(3 + hz_next(r) % 4); /* 3..6 notches */
    int8_t step = w->left > 0 ? 1 : -1;
    w->left -= step;
    w->in_burst--;
    *out     = step;
    *wait_ms = (w->in_burst == 0 && w->left != 0) ? ms(hz_uniform(r, 120.0f, 300.0f))
                                                   : ms(hz_lognormal(r, 40.0f, 0.30f, 15.0f, 120.0f));
    return true;
}
