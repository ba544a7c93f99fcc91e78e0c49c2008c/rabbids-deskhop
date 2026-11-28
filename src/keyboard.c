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

#include "main.h"

/* ==================================================== *
 * Hotkeys to trigger actions via the keyboard.
 * ==================================================== */

hotkey_combo_t hotkeys[] = {
    /* Output switching is handled by the leader-key state machine below, not by
       this table (see process_keyboard_report / handle_output_leader). */

    /* Pressing right ALT + right CTRL toggles the slow mouse mode */
    {.modifier       = KEYBOARD_MODIFIER_RIGHTALT | KEYBOARD_MODIFIER_RIGHTCTRL,
     .keys           = {},
     .key_count      = 0,
     .pass_to_os     = true,
     .acknowledge    = true,
     .action_handler = &mouse_zoom_hotkey_handler},

    /* Switch lock */
    {.modifier       = KEYBOARD_MODIFIER_RIGHTCTRL,
     .keys           = {HID_KEY_K},
     .key_count      = 1,
     .acknowledge    = true,
     .action_handler = &switchlock_hotkey_handler},

    /* Screen lock */
    {.modifier       = KEYBOARD_MODIFIER_RIGHTCTRL,
     .keys           = {HID_KEY_L},
     .key_count      = 1,
     .acknowledge    = true,
     .action_handler = &screenlock_hotkey_handler},

#if KEY_ROUTING_TOGGLE_KEY
    /* Key routing rules on / off (key_routing.conf `toggle`, not persisted, see KEY_ROUTING.md) */
    {.modifier       = KEY_ROUTING_TOGGLE_MOD,
     .keys           = {KEY_ROUTING_TOGGLE_KEY},
     .key_count      = 1,
     .acknowledge    = true,
     .action_handler = &key_routing_hotkey_handler},
#endif

    /* Toggle gaming mode */
    {.modifier       = KEYBOARD_MODIFIER_LEFTCTRL | KEYBOARD_MODIFIER_RIGHTSHIFT,
     .keys           = {HID_KEY_G},
     .key_count      = 1,
     .acknowledge    = true,
     .action_handler = &toggle_gaming_mode_handler},

    /* Enable screensaver pong for active output */
    {.modifier       = KEYBOARD_MODIFIER_LEFTCTRL | KEYBOARD_MODIFIER_RIGHTSHIFT,
     .keys           = {HID_KEY_S},
     .key_count      = 1,
     .acknowledge    = true,
     .action_handler = &enable_screensaver_pong_hotkey_handler},

    /* Enable screensaver jitter for active output */
    {.modifier       = KEYBOARD_MODIFIER_LEFTCTRL | KEYBOARD_MODIFIER_RIGHTSHIFT,
     .keys           = {HID_KEY_J},
     .key_count      = 1,
     .acknowledge    = true,
     .action_handler = &enable_screensaver_jitter_hotkey_handler},

    /* Disable screensaver for active output */
    {.modifier       = KEYBOARD_MODIFIER_LEFTCTRL | KEYBOARD_MODIFIER_RIGHTSHIFT,
     .keys           = {HID_KEY_X},
     .key_count      = 1,
     .acknowledge    = true,
     .action_handler = &disable_screensaver_hotkey_handler},

    /* Erase stored config */
    {.modifier       = KEYBOARD_MODIFIER_RIGHTSHIFT,
     .keys           = {HID_KEY_F12, HID_KEY_D},
     .key_count      = 2,
     .acknowledge    = true,
     .action_handler = &wipe_config_hotkey_handler},

    /* Record switch y coordinate  */
    {.modifier       = KEYBOARD_MODIFIER_RIGHTSHIFT,
     .keys           = {HID_KEY_F12, HID_KEY_Y},
     .key_count      = 2,
     .acknowledge    = true,
     .action_handler = &screen_border_hotkey_handler},

    /* Switch to configuration mode  */
    {.modifier       = KEYBOARD_MODIFIER_LEFTCTRL | KEYBOARD_MODIFIER_RIGHTSHIFT,
     .keys           = {HID_KEY_C, HID_KEY_O},
     .key_count      = 2,
     .acknowledge    = true,
     .action_handler = &config_enable_hotkey_handler},

    /* Hold down left shift + right shift + F12 + A ==> firmware upgrade mode for board A (kbd) */
    {.modifier       = KEYBOARD_MODIFIER_RIGHTSHIFT | KEYBOARD_MODIFIER_LEFTSHIFT,
     .keys           = {HID_KEY_A},
     .key_count      = 1,
     .acknowledge    = true,
     .action_handler = &fw_upgrade_hotkey_handler_A},

    /* Hold down left shift + right shift + F12 + B ==> firmware upgrade mode for board B (mouse) */
    {.modifier       = KEYBOARD_MODIFIER_RIGHTSHIFT | KEYBOARD_MODIFIER_LEFTSHIFT,
     .keys           = {HID_KEY_B},
     .key_count      = 1,
     .acknowledge    = true,
     .action_handler = &fw_upgrade_hotkey_handler_B}};

/* ============================================================ *
 * Detect if any hotkeys were pressed
 * ============================================================ */

/* Tries to find if the keyboard report contains key, returns true/false */
bool key_in_report(uint8_t key, const hid_keyboard_report_t *report) {
    for (int j = 0; j < KEYS_IN_USB_REPORT; j++) {
        if (key == report->keycode[j]) {
            return true;
        }
    }

    return false;
}

/* Removes a key from the report, keeping the remaining keys packed */
static void remove_key(hid_keyboard_report_t *report, uint8_t key) {
    int n = 0;

    for (int i = 0; i < KEYS_IN_USB_REPORT; i++)
        if (report->keycode[i] != key)
            report->keycode[n++] = report->keycode[i];

    while (n < KEYS_IN_USB_REPORT)
        report->keycode[n++] = 0;
}

/* Check if the current report matches a specific hotkey passed on */
bool check_specific_hotkey(hotkey_combo_t keypress, const hid_keyboard_report_t *report) {
    /* We expect all modifiers specified to be detected in the report */
    if (keypress.modifier != (report->modifier & keypress.modifier))
        return false;

    for (int n = 0; n < keypress.key_count; n++) {
        if (!key_in_report(keypress.keys[n], report)) {
            return false;
        }
    }

    /* Getting here means all of the keys were found. */
    return true;
}

/* Go through the list of hotkeys, check if any of them match. */
hotkey_combo_t *check_all_hotkeys(hid_keyboard_report_t *report, device_t *state) {
    for (int n = 0; n < ARRAY_SIZE(hotkeys); n++) {
        if (check_specific_hotkey(hotkeys[n], report)) {
            return &hotkeys[n];
        }
    }

    return NULL;
}

/* Leader-key switching configuration, built from user_config.h. */
static const leader_cfg_t leader_cfg = {
    .leader_key    = HOTKEY_LEADER_KEY,
    .select_a      = HOTKEY_SELECT_A,
    .select_b      = HOTKEY_SELECT_B,
    .toggle        = HOTKEY_SWITCH_TOGGLE,
    .double_tap    = HOTKEY_LEADER_DOUBLE_TAP,
    .tap_window_ms = HOTKEY_LEADER_TAP_WINDOW_MS,
    .timeout_ms    = HOTKEY_LEADER_TIMEOUT_MS,
};

/* Run the (pure) leader state machine for one keyboard's report and apply its
   decision. Strips the sequence keys from `report` (in place); returns true if
   the report belongs to a sequence (hotkeys must not see it). */
static bool handle_output_leader(device_t *state, hid_keyboard_report_t *report, uint8_t itf) {
    if (itf >= MAX_DEVICES)
        return false;

    leader_report_t lr = {.modifier = report->modifier};
    for (int i = 0; i < LEADER_KEYS && i < KEYS_IN_USB_REPORT; i++)
        lr.keycode[i] = report->keycode[i];

    leader_result_t result = leader_process(&state->leader[itf], &leader_cfg, &lr, time_us_64());

    for (int i = 0; i < LEADER_KEYS && i < KEYS_IN_USB_REPORT; i++)
        report->keycode[i] = lr.keycode[i];

    bool is_switch = result == LEADER_SWITCH_A || result == LEADER_SWITCH_B
                  || result == LEADER_SWITCH_TOGGLE;

    /* Locked: the selector is still withheld, but nothing switches, so no
       blink that would claim otherwise. */
    if (is_switch && !state->switch_lock)
        blink_led(state);

    switch (result) {
        case LEADER_SWITCH_A:
            select_output_a_hotkey_handler(state, report);
            return true;
        case LEADER_SWITCH_B:
            select_output_b_hotkey_handler(state, report);
            return true;
        case LEADER_SWITCH_TOGGLE:
            output_toggle_hotkey_handler(state, report);
            return true;
        case LEADER_CONSUME:
            return true;
        case LEADER_PASS:
        default:
            return false;
    }
}

/* ==================================================== *
 * Keyboard State Management
 * ==================================================== */

/* Update the keyboard state for a specific device */
void update_kbd_state(device_t *state, hid_keyboard_report_t *report, uint8_t device_idx) {
    /* Ensure device_idx is within bounds */
    if (device_idx >= MAX_DEVICES)
        return;

    /* Update the keyboard state for this device */
    memcpy(&state->local_kbd_states[device_idx], report, sizeof(hid_keyboard_report_t));

    /* Track the largest keyboard index we have */
    if (state->max_kbd_idx < device_idx)
        state->max_kbd_idx = device_idx;
}

/* Update the struct storing the state of the keyboard(s) connected to the other board */
void update_remote_kbd_state(device_t *state, hid_keyboard_report_t *report) {
    memcpy(&state->remote_kbd_state, report, sizeof(hid_keyboard_report_t));
}

/* Add keys from source to destination, avoiding duplicates */
static void add_keys(hid_keyboard_report_t *dest, const hid_keyboard_report_t *src) {
    for (uint8_t i = 0; i < KEYS_IN_USB_REPORT; i++) {
        uint8_t key = src->keycode[i];
        
        if (key == 0 || key_in_report(key, dest))
            continue;
            
        uint8_t *empty_slot = memchr(dest->keycode, 0, KEYS_IN_USB_REPORT);
        if (empty_slot)
            *empty_slot = key;
    }
}

/* Release all keys */
void release_all_keys(device_t *state) {
    memset(state->local_kbd_states, 0, sizeof(state->local_kbd_states));
    memset(&state->remote_kbd_state, 0, sizeof(hid_keyboard_report_t));

    /* Both boards release everything on an output switch, so neither PC holds
       anything the keypad split sent it. */
    route_state_reset(&state->route);
    
    static hid_keyboard_report_t empty_report = {0};
    queue_kbd_report(&empty_report, state);
}


/* Combine the keyboards plugged into this board */
static void combine_local_kbd_states(device_t *state, hid_keyboard_report_t *combined_report) {
    memset(combined_report, 0, sizeof(hid_keyboard_report_t));

    /* Combine all local keyboards up to max_kbd_idx */
    for (uint8_t i = 0; i <= state->max_kbd_idx; i++) {
        combined_report->modifier |= state->local_kbd_states[i].modifier;
        add_keys(combined_report, &state->local_kbd_states[i]);
    }
}

static void add_remote_kbd_state(device_t *state, hid_keyboard_report_t *combined_report) {
    combined_report->modifier |= state->remote_kbd_state.modifier;
    add_keys(combined_report, &state->remote_kbd_state);
}

/* Combine all keyboard states into a single report */
void combine_kbd_states(device_t *state, hid_keyboard_report_t *combined_report) {
    combine_local_kbd_states(state, combined_report);
    add_remote_kbd_state(state, combined_report);
}

/* ==================================================== *
 * Keyboard Queue Section
 * ==================================================== */

static bool send_keyboard_report(hid_keyboard_report_t *report) {
    /* Boot protocol uses the 8-byte keyboard report without a report ID. */
    if (tud_hid_n_get_protocol(ITF_NUM_HID) == HID_PROTOCOL_BOOT)
        return tud_hid_n_report(ITF_NUM_HID, 0, report, sizeof(*report));

    /* Otherwise, use the report ID for the keyboard interface */
    return tud_hid_keyboard_report(REPORT_ID_KEYBOARD, report->modifier, report->keycode);
}

void process_kbd_queue_task(device_t *state) {
    hid_keyboard_report_t report;

    /* If we're not connected, we have nowhere to send reports to. */
    if (!state->tud_connected)
        return;

    /* Peek first, if there is anything there... */
    if (!queue_try_peek(&state->kbd_queue, &report))
        return;

    /* If we are suspended, let's wake the host up */
    if (tud_suspended())
        tud_remote_wakeup();

    /* If it's not ok to send yet, we'll try on the next pass */
    if (!tud_hid_n_ready(ITF_NUM_HID))
        return;

    bool succeeded = send_keyboard_report(&report);

    /* ... then we can remove it from the queue. Race conditions shouldn't happen [tm] */
    if (succeeded)
        queue_try_remove(&state->kbd_queue, &report);
}

void queue_kbd_report(hid_keyboard_report_t *report, device_t *state) {
    /* It wouldn't be fun to queue up a bunch of messages and then dump them all on host */
    if (!state->tud_connected)
        return;

    queue_try_add(&state->kbd_queue, report);
}

/* Deliver a keyboard report to one output: queued locally if that output is
   this board's PC, else sent to the other board through UART. */
static void route_kbd_report(hid_keyboard_report_t *report, uint8_t output, device_t *state) {
    if (output == BOARD_ROLE) {
        queue_kbd_report(report, state);
        state->last_activity[BOARD_ROLE] = time_us_64();
    } else {
        queue_packet((uint8_t *)report, KEYBOARD_REPORT_MSG, KBD_REPORT_LENGTH);
    }
}

static void to_route_report(const hid_keyboard_report_t *src, route_report_t *dst) {
    dst->modifier = src->modifier;
    for (int i = 0; i < ROUTE_KEYS && i < KEYS_IN_USB_REPORT; i++)
        dst->keycode[i] = src->keycode[i];
}

/* Field by field: route_report_t has no `reserved` byte, so never memcpy. */
static void from_route_report(const route_report_t *src, hid_keyboard_report_t *dst) {
    memset(dst, 0, sizeof(*dst));
    dst->modifier = src->modifier;
    for (int i = 0; i < ROUTE_KEYS && i < KEYS_IN_USB_REPORT; i++)
        dst->keycode[i] = src->keycode[i];
}

/* The rules of key_routing.conf, generated at build time (key_routing_config.h). */
static const route_rules_t key_rules = {
    .keys = {KEY_ROUTING_KEYS_A, KEY_ROUTING_KEYS_B},
    .mods = {KEY_ROUTING_MODS_A, KEY_ROUTING_MODS_B},
};

/* The output that isn't active: where the keys pinned to it must still go. */
static uint8_t away_output(device_t *state) {
    return state->active_output == OUTPUT_A ? OUTPUT_B : OUTPUT_A;
}

/* True while the keyboard is split: some keys are pinned to the inactive PC. */
static bool route_split_active(device_t *state) {
    return state->routing_enabled && route_rules_any(&key_rules, away_output(state));
}

/* Split the local keyboards between the two PCs (see KEY_ROUTING.md). */
static void split_local_kbd_states(device_t *state, route_report_t *to_away, route_report_t *rest) {
    hid_keyboard_report_t local;
    route_report_t in;

    combine_local_kbd_states(state, &local);
    to_route_report(&local, &in);
    route_split(&in, &key_rules, away_output(state), to_away, rest);
}

/* What this board's PC must hold: the local keyboards (only this PC's share of
   them while the keyboard is split) plus what the other board sent. Without the
   share, a board receiving a report would leak its own unsplit local keys to
   its PC: Right Ctrl + keypad 1 held on B's keyboard would ride along with text
   injected into B, a letter held on A's keyboard would stick on PC A. */
void combine_kbd_states_for_pc(device_t *state, hid_keyboard_report_t *combined_report) {
    if (!route_split_active(state)) {
        combine_kbd_states(state, combined_report);
        return;
    }

    route_report_t to_away, rest;
    split_local_kbd_states(state, &to_away, &rest);
    from_route_report(BOARD_ROLE == state->active_output ? &rest : &to_away, combined_report);
    add_remote_kbd_state(state, combined_report);
}

/* Send one PC its share of the local keyboards: over UART as is (the other
   board adds its own share), or to our own PC merged with the remote state. */
static void deliver_share(const route_report_t *share, uint8_t output, device_t *state) {
    hid_keyboard_report_t report;
    from_route_report(share, &report);

    if (output == BOARD_ROLE)
        add_remote_kbd_state(state, &report);

    route_kbd_report(&report, output, state);
}

/* Turning the rules off while a pinned key is held on the inactive PC: release
   it there, or it sticks. */
void key_routing_release_away(device_t *state) {
    if (!state->routing_enabled || !state->route.away_down)
        return;

    hid_keyboard_report_t empty_report = {0};
    route_kbd_report(&empty_report, away_output(state), state);
}

/* Split keyboard: pinned keys go to the inactive PC, everything else to the
   active one. Each PC gets a report only when its part changed: typing on the
   active PC doesn't spam the other one, and a pinned-key event doesn't
   overwrite the active PC's state (shared with COM injection). */
static void send_key_split(device_t *state) {
    route_report_t in, to_away, rest;
    hid_keyboard_report_t local;
    bool send_away, send_rest;
    uint8_t away = away_output(state);

    combine_local_kbd_states(state, &local);
    to_route_report(&local, &in);
    route_step(&in, &key_rules, away, &state->route, &to_away, &rest, &send_away, &send_rest);

    if (send_rest)
        deliver_share(&rest, state->active_output, state);
    if (send_away)
        deliver_share(&to_away, away, state);
}

/* If keys need to go locally, queue packet to kbd queue, else send them through UART */
void send_key(hid_keyboard_report_t *report, device_t *state) {
    /* Keys pinned to the inactive PC go there, the rest to the active one (see
       KEY_ROUTING.md). Nothing pinned to the inactive PC: the whole report
       goes to the active one unsplit, so it never gets two reports for one event. */
    if (route_split_active(state)) {
        send_key_split(state);
        return;
    }

    /* Create a combined report from all device states */
    hid_keyboard_report_t combined_report;
    combine_kbd_states(state, &combined_report);

    route_kbd_report(&combined_report, state->active_output, state);
}

/* Decide if consumer control reports go local or to the other board */
void send_consumer_control(uint8_t *raw_report, device_t *state) {
    if (CURRENT_BOARD_IS_ACTIVE_OUTPUT) {
        queue_cc_packet(raw_report, state);
        state->last_activity[BOARD_ROLE] = time_us_64();
    } else {
        queue_packet((uint8_t *)raw_report, CONSUMER_CONTROL_MSG, CONSUMER_CONTROL_LENGTH);
    }
}

/* Decide if consumer control reports go local or to the other board */
void send_system_control(uint8_t *raw_report, device_t *state) {
    if (CURRENT_BOARD_IS_ACTIVE_OUTPUT) {
        queue_system_packet(raw_report, state);
        state->last_activity[BOARD_ROLE] = time_us_64();
    } else {
        queue_packet((uint8_t *)raw_report, SYSTEM_CONTROL_MSG, SYSTEM_CONTROL_LENGTH);
    }
}

/* ==================================================== *
 * Parse and interpret the keys pressed on the keyboard
 * ==================================================== */

void process_keyboard_report(uint8_t *raw_report, int length, uint8_t itf, hid_interface_t *iface) {
    hid_keyboard_report_t new_report = {0};
    device_t *state                  = &global_state;
    hotkey_combo_t *hotkey           = NULL;

    if (length < KBD_REPORT_LENGTH)
        return;

    /* No more keys accepted if we're about to reboot */
    if (global_state.reboot_requested)
        return;

    extract_kbd_data(raw_report, length, itf, iface, &new_report);

    /* The routing toggle (Right Ctrl + Num Lock by default) fires once per
       press: until its key is released, it is withheld from every report, so a
       pinned key pressed meanwhile neither re-fires the toggle (and gets
       swallowed) nor sends a late toggle key to a PC. */
    if (state->routing_toggle_latched && itf == state->routing_toggle_itf) {
        if (key_in_report(KEY_ROUTING_TOGGLE_KEY, &new_report))
            remove_key(&new_report, KEY_ROUTING_TOGGLE_KEY);
        else
            state->routing_toggle_latched = false;
    }

    /* Output-switching leader sequence (tap the leader key, then a selector).
       It strips the leader and selector from the report until they are
       released, so they never reach a PC (no phantom key), while every other
       key and every release still does. Runs before the state is stored, so
       nothing combined later (GET_REPORT, the other board) sees them either. A
       switch releases everything first, then the stripped report goes to the
       new output (keys typed right after the selector are not lost). */
    bool in_sequence = handle_output_leader(state, &new_report, itf);

    /* Update the keyboard state for this device */
    update_kbd_state(state, &new_report, itf);

    if (in_sequence) {
        send_key(&new_report, state);
        return;
    }

    /* Check if any (non-switching) hotkey was pressed */
    hotkey = check_all_hotkeys(&new_report, state);

    /* ... and take appropriate action */
    if (hotkey != NULL) {
        /* Provide visual feedback we received the action */
        if (hotkey->acknowledge)
            blink_led(state);

        /* Execute the corresponding handler */
        hotkey->action_handler(state, &new_report);

        /* Routing toggle: latch its key on this interface until it is released,
           and drop it from the stored state right away, so no combined report
           (e.g. one built for injected keys) carries it to a PC. */
        if (hotkey->action_handler == (action_handler_t)&key_routing_hotkey_handler
            && itf < MAX_DEVICES) {
            state->routing_toggle_latched = true;
            state->routing_toggle_itf     = itf;
            remove_key(&state->local_kbd_states[itf], KEY_ROUTING_TOGGLE_KEY);
        }

        /* And pass the key to the output PC if configured to do so. */
        if (!hotkey->pass_to_os)
            return;
    }

    /* This method will decide if the key gets queued locally or sent through UART */
    send_key(&new_report, state);
}

void process_consumer_report(uint8_t *raw_report, int length, uint8_t itf, hid_interface_t *iface) {
    /* Consumer interfaces may omit the report ID. */
    int data_len = length - iface->uses_report_id;

    if (data_len <= 0)
        return;

    uint8_t *data = raw_report + iface->uses_report_id;
    uint8_t new_report[CONSUMER_CONTROL_LENGTH] = {0};
    uint16_t *report_ptr = (uint16_t *)new_report;
    device_t *state = &global_state;
    keyboard_t *keyboard = get_keyboard(iface, raw_report[0]);

    /* If consumer control is variable, read the values from cc_array and send as array. */
    if (iface->consumer.is_variable) {
        for (int i = 0; i < MAX_CC_BUTTONS && i < 8 * data_len; i++) {
            int bit_idx = i % 8;
            int byte_idx = i >> 3;

            if ((data[byte_idx] >> bit_idx) & 1) {
                report_ptr[0] = keyboard->cc_array[i];
            }
        }
    }
    else {
        for (int i = 0; i < data_len && i < CONSUMER_CONTROL_LENGTH; i++)
            new_report[i] = data[i];
    }

    if (CURRENT_BOARD_IS_ACTIVE_OUTPUT) {
        send_consumer_control(new_report, state);
    } else {
        queue_packet((uint8_t *)new_report, CONSUMER_CONTROL_MSG, CONSUMER_CONTROL_LENGTH);
    }
}

void process_system_report(uint8_t *raw_report, int length, uint8_t itf, hid_interface_t *iface) {
    int data_len = length - iface->uses_report_id;

    if (data_len < SYSTEM_CONTROL_LENGTH)
        return;

    uint8_t *data = raw_report + iface->uses_report_id;
    uint16_t new_report = data[0];
    uint8_t *report_ptr = (uint8_t *)&new_report;
    device_t *state = &global_state;

    if (CURRENT_BOARD_IS_ACTIVE_OUTPUT) {
        send_system_control(report_ptr, state);
    } else {
        queue_packet(report_ptr, SYSTEM_CONTROL_MSG, SYSTEM_CONTROL_LENGTH);
    }
}

/* Look up a registered report ID, falling back to the primary keyboard if unknown. */
keyboard_t *get_keyboard(hid_interface_t *iface, uint8_t report_id) {
    if (!iface->uses_report_id)
        return &iface->keyboards[PRIMARY_KEYBOARD];

    for (int i = 0; i < iface->num_keyboards && i < MAX_KEYBOARDS; i++) {
        if (iface->keyboards[i].report_id == report_id)
            return &iface->keyboards[i];
    }

    /* If nothing else is matched, return the primary keyboard. */
    return &iface->keyboards[PRIMARY_KEYBOARD];
}

/* Parse-time counterpart: return the next free slot for an unseen report ID. The caller
    commits that slot by increasing num_keyboards after processing a descriptor value. */
keyboard_t *get_or_add_keyboard(hid_interface_t *iface, uint8_t report_id) {
    if (!iface->uses_report_id)
        return &iface->keyboards[PRIMARY_KEYBOARD];

    for (int i = 0; i < iface->num_keyboards && i < MAX_KEYBOARDS; i++) {
        if (iface->keyboards[i].report_id == report_id)
            return &iface->keyboards[i];
    }

    if (iface->num_keyboards >= MAX_KEYBOARDS)
        return &iface->keyboards[PRIMARY_KEYBOARD];

    keyboard_t *kb = &iface->keyboards[iface->num_keyboards];

    kb->report_id      = report_id;
    kb->uses_report_id = true;

    return kb;
}
