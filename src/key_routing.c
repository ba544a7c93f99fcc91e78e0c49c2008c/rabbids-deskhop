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

#include "key_routing.h"

bool route_key_pinned(const route_rules_t *rules, uint8_t output, uint8_t key) {
    if (output > 1)
        return false;
    return (rules->keys[output][key >> 3] >> (key & 7)) & 1;
}

bool route_rules_any(const route_rules_t *rules, uint8_t output) {
    if (output > 1)
        return false;
    if (rules->mods[output])
        return true;
    for (int i = 0; i < 32; i++)
        if (rules->keys[output][i])
            return true;
    return false;
}

bool route_allowed(const route_rules_t *rules, uint8_t output, uint8_t modifier, uint8_t key) {
    if (output > 1)
        return false;

    uint8_t other = output == 0 ? 1 : 0;
    if (modifier & rules->mods[other])
        return false;
    return key == 0 || !route_key_pinned(rules, other, key);
}

void route_split(const route_report_t *in, const route_rules_t *rules, uint8_t away,
                 route_report_t *to_away, route_report_t *rest) {
    route_report_t p = {0}, r = {0};
    int np = 0, nr = 0;
    uint8_t away_mods = away <= 1 ? rules->mods[away] : 0;

    for (int i = 0; i < ROUTE_KEYS; i++) {
        uint8_t key = in->keycode[i];

        if (key == 0)
            continue;

        if (route_key_pinned(rules, away, key))
            p.keycode[np++] = key;
        else
            r.keycode[nr++] = key;
    }

    p.modifier = in->modifier & away_mods;
    r.modifier = in->modifier & (uint8_t)~away_mods;

    /* Written last so that `in` may alias `to_away` or `rest`. */
    *to_away = p;
    *rest    = r;
}

void route_local_share(const route_report_t *local, const route_rules_t *rules,
                       uint8_t active_output, uint8_t board_output, route_report_t *share) {
    route_report_t to_away, rest;
    uint8_t away = active_output == 0 ? 1 : 0;

    route_split(local, rules, away, &to_away, &rest);
    *share = board_output == active_output ? rest : to_away;
}

void route_state_reset(route_state_t *state) {
    memset(state, 0, sizeof(*state));
}

void route_step(const route_report_t *in, const route_rules_t *rules, uint8_t away,
                route_state_t *state, route_report_t *to_away, route_report_t *rest,
                bool *send_away, bool *send_rest) {
    route_split(in, rules, away, to_away, rest);

    bool away_down   = to_away->keycode[0] != 0 || to_away->modifier != 0;
    *send_away       = away_down || state->away_down;
    state->away_down = away_down;

    /* route_split packs keys in a stable order, so a byte compare is exact. */
    *send_rest = !state->rest_sent || memcmp(rest, &state->last_rest, sizeof(*rest)) != 0;
    state->rest_sent = true;
    state->last_rest = *rest;
}
