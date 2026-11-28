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

#include "leader.h"

static bool lr_key_in(const leader_report_t *r, uint8_t key) {
    if (key == 0)
        return false;
    for (int i = 0; i < LEADER_KEYS; i++)
        if (r->keycode[i] == key)
            return true;
    return false;
}

static bool withheld(const leader_state_t *s, uint8_t key) {
    for (int i = 0; i < LEADER_KEYS; i++)
        if (s->withheld[i] == key)
            return true;
    return false;
}

static void withhold(leader_state_t *s, uint8_t key) {
    if (key == 0 || withheld(s, key))
        return;
    for (int i = 0; i < LEADER_KEYS; i++)
        if (s->withheld[i] == 0) {
            s->withheld[i] = key;
            return;
        }
}

/* Forget the withheld keys that are no longer held. */
static void forget_released(leader_state_t *s, const leader_report_t *r) {
    for (int i = 0; i < LEADER_KEYS; i++)
        if (s->withheld[i] && !lr_key_in(r, s->withheld[i]))
            s->withheld[i] = 0;
}

/* Remove the withheld keys from the report, keeping the others packed. */
static void strip_withheld(const leader_state_t *s, leader_report_t *r) {
    int n = 0;
    for (int i = 0; i < LEADER_KEYS; i++)
        if (!withheld(s, r->keycode[i]))
            r->keycode[n++] = r->keycode[i];
    while (n < LEADER_KEYS)
        r->keycode[n++] = 0;
}

/* True if something other than the leader is held (another key or a modifier):
   the user is typing, the sequence is abandoned. */
static bool lr_other_than_leader(const leader_report_t *r, uint8_t leader_key) {
    if (r->modifier)
        return true;
    for (int i = 0; i < LEADER_KEYS; i++)
        if (r->keycode[i] && r->keycode[i] != leader_key)
            return true;
    return false;
}

/* True if the only thing held is the leader key (no other keys, no modifiers). */
static bool lr_leader_only(const leader_report_t *r, uint8_t leader_key) {
    return lr_key_in(r, leader_key) && !lr_other_than_leader(r, leader_key);
}

static leader_result_t step(leader_state_t *s, const leader_cfg_t *cfg,
                            const leader_report_t *report, uint64_t now_us) {
    const bool leader_dn = lr_key_in(report, cfg->leader_key);
    const bool rising    = leader_dn && !s->prev_down;
    s->prev_down = leader_dn;

    /* Fast path: the vast majority of reports are normal typing with no sequence
       in progress. Do the minimum work and return before any timers/selectors. */
    if (s->state == LEADER_IDLE && !rising)
        return LEADER_PASS;

    /* Keys other than the leader, ignoring the ones already withheld (a
       still-held selector or leader must not cancel the next step). */
    leader_report_t others = *report;
    strip_withheld(s, &others);
    const bool diverged = lr_other_than_leader(&others, cfg->leader_key);

    switch (s->state) {
        case LEADER_ARMED: {
            if (now_us - s->time_us > (uint64_t)cfg->timeout_ms * 1000) {
                s->state = LEADER_IDLE;
                break; /* window expired: fall through to normal handling */
            }
            /* Look up the selector only now that we are actually armed. */
            leader_result_t sel = LEADER_PASS;
            uint8_t sel_key     = 0;
            if (lr_key_in(&others, cfg->select_a)) {
                sel = LEADER_SWITCH_A;      sel_key = cfg->select_a;
            } else if (lr_key_in(&others, cfg->select_b)) {
                sel = LEADER_SWITCH_B;      sel_key = cfg->select_b;
            } else if (lr_key_in(&others, cfg->toggle)) {
                sel = LEADER_SWITCH_TOGGLE; sel_key = cfg->toggle;
            }

            if (sel != LEADER_PASS) {
                /* The selector never reaches a PC; keys pressed with it (fast
                   typing after the switch) go through to the new output. */
                withhold(s, sel_key);
                s->state = LEADER_IDLE;
                return sel;
            }
            /* A different key: sequence abandoned, let it through. */
            if (diverged) {
                s->state = LEADER_IDLE;
                return LEADER_PASS;
            }
            /* One more leader tap (triple tap, "nothing happened" retry):
               withhold it too and restart the selector window. */
            if (rising) {
                withhold(s, cfg->leader_key);
                s->time_us = now_us;
            }
            return LEADER_CONSUME; /* holding/releasing the leader: keep waiting */
        }

        case LEADER_FIRST_TAP:
            if (now_us - s->time_us > (uint64_t)cfg->tap_window_ms * 1000) {
                s->state = LEADER_IDLE;
                break; /* too slow for a double-tap: treat as a fresh report */
            }
            if (diverged) { /* typing: abandon, the other key goes through */
                s->state = LEADER_IDLE;
                return LEADER_PASS;
            }
            if (rising) { /* second tap within the window -> armed */
                withhold(s, cfg->leader_key);
                s->state   = LEADER_ARMED;
                s->time_us = now_us;
            }
            return LEADER_CONSUME; /* holding/releasing a tap: keep waiting */

        case LEADER_IDLE:
        default:
            break;
    }

    /* Arm on a fresh leader tap (its own key, nothing else held). */
    if (s->state == LEADER_IDLE && rising && lr_leader_only(&others, cfg->leader_key)) {
        withhold(s, cfg->leader_key);
        s->state   = cfg->double_tap ? LEADER_FIRST_TAP : LEADER_ARMED;
        s->time_us = now_us;
        return LEADER_CONSUME;
    }

    return LEADER_PASS;
}

leader_result_t leader_process(leader_state_t *s, const leader_cfg_t *cfg,
                               leader_report_t *report, uint64_t now_us) {
    /* A withheld key stays withheld until released, whatever the state: a
       leader held past a window never leaks to the PC, a selector held after
       the switch never reaches the new output. */
    forget_released(s, report);

    leader_result_t result = step(s, cfg, report, now_us);

    strip_withheld(s, report);
    return result;
}
