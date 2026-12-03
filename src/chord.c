/*
 * This file is part of DeskHop (https://github.com/hrvach/deskhop).
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3.
 *
 * See the file LICENSE for the full license text.
 */
#include "chord.h"

#define MS(x) ((uint64_t)(x) * 1000u)

/* Buttons as forwarded in the current state (raw minus what is withheld). */
static uint8_t visible(const chord_state_t *s, uint8_t raw) {
    if (s->state == CHORD_PENDING)
        return raw & (uint8_t)~s->pending;
    if (s->state == CHORD_HELD)
        return raw & (uint8_t)~CHORD_BTN_LR;
    return raw;
}

static uint32_t mag(int32_t v) { return v < 0 ? (uint32_t)-v : (uint32_t)v; }

chord_result_t chord_process(chord_state_t *s, const chord_cfg_t *cfg, uint8_t buttons,
                             int32_t dx, int32_t dy, uint64_t now_us, chord_out_t *o) {
    o->has_pre = false;
    uint8_t prev = s->raw;
    s->raw = buttons;

    if (!cfg->enabled) {
        o->out = buttons;
        return CHORD_PASS;
    }

    /* A second chord must come soon after the first one. */
    if (s->armed && s->state == CHORD_IDLE && now_us - s->t_chord_end_us > MS(cfg->double_window_ms))
        s->armed = false;

    uint8_t lr = buttons & CHORD_BTN_LR, prev_lr = prev & CHORD_BTN_LR;

    switch (s->state) {
        case CHORD_IDLE:
            /* left or right goes down alone, nothing else held: withhold it */
            if (prev == 0 && (lr == CHORD_BTN_LEFT || lr == CHORD_BTN_RIGHT) && buttons == lr) {
                s->state = CHORD_PENDING;
                s->pending = lr;
                s->t_pending_us = now_us;
                s->moved = 0;
            } else if (prev == 0 && buttons == CHORD_BTN_LR) {
                /* both in the same report: a chord at once */
                s->state = CHORD_HELD;
                s->t_pending_us = now_us;
            }
            break;

        case CHORD_PENDING: {
            uint8_t other = CHORD_BTN_LR & (uint8_t)~s->pending;
            bool in_time = now_us - s->t_pending_us <= MS(cfg->chord_window_ms);
            s->moved += mag(dx) + mag(dy);
            if ((lr & s->pending) && !(lr & other) && s->moved > cfg->move_flush) {
                /* the pointer moves (drag): press first, then this movement */
                s->state = CHORD_IDLE;
                s->armed = false;
                o->has_pre = true;
                o->pre = prev | s->pending;
                o->out = buttons;
                return CHORD_PASS;
            }
            if ((lr & other) && (lr & s->pending) && in_time && (buttons & (uint8_t)~CHORD_BTN_LR) == 0) {
                s->state = CHORD_HELD;  /* chord: both swallowed */
            } else if (!(lr & s->pending)) {
                /* released before the other came: replay the press, then this
                   report (the release) */
                s->state = CHORD_IDLE;
                o->has_pre = true;
                o->pre = prev | s->pending;
                o->out = buttons;
                s->armed = false;
                return CHORD_PASS;
            } else if (!in_time || (buttons & (uint8_t)~s->pending)) {
                /* too late, or another button joined: plain press from now on */
                s->state = CHORD_IDLE;
                s->armed = false;
            }
            break;
        }

        case CHORD_HELD:
            if (lr == 0 && prev_lr != 0) {
                s->state = CHORD_IDLE;
                o->out = visible(s, buttons);
                bool second = s->armed && s->t_pending_us - s->t_chord_end_us <= MS(cfg->double_window_ms);
                if (second) {
                    s->armed = false;
                    return CHORD_SWITCH;
                }
                s->armed = true;
                s->t_chord_end_us = now_us;
                return CHORD_PASS;
            }
            break;
    }

    o->out = visible(s, buttons);
    return CHORD_PASS;
}

bool chord_tick(chord_state_t *s, const chord_cfg_t *cfg, uint64_t now_us, chord_out_t *o) {
    o->has_pre = false;
    if (!cfg->enabled || s->state != CHORD_PENDING)
        return false;
    if (now_us - s->t_pending_us <= MS(cfg->chord_window_ms))
        return false;
    /* window expired with the button still down: it was a plain press */
    s->state = CHORD_IDLE;
    s->armed = false;
    o->out = s->raw;
    return true;
}
