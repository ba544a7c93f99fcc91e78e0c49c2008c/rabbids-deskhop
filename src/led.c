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

static const uint64_t short_idle_timeout_us = 1000000;
static const uint64_t long_idle_timeout_us = 120 * short_idle_timeout_us;

/* LED_HID_ACTIVITY: how long after the last report the LED keeps flickering,
   and the half-period of the fast flicker (10 Hz; led_activity_task runs at 100 Hz). */
static const uint32_t hid_activity_window_us = 150000;
static const uint32_t hid_flicker_half_us    = 50000;

/* "Dark room": a human touched a local keyboard/mouse (core1, USB host). Tell
   the other board at once when it may be dark, then at most once a second so
   its idle timer follows ours. */
static const uint32_t human_sync_ms = 1000;

void note_human_input(device_t *state) {
    uint32_t now = (uint32_t)(time_us_64() / 1000);
    state->last_human_ms = now;
    if (state->led_dark.dark || now - state->human_sent_ms >= human_sync_ms) {
        state->human_sent_ms = now;
        uart_packet_t packet = {.type = HUMAN_INPUT_MSG};
        queue_try_add(&global_state.uart_tx_queue, &packet);
    }
    state->led_dark.dark = false; /* now, not at the next 30 Hz LED pass */
}

static bool leds_dark(device_t *state) {
    return led_dark_step(&state->led_dark, (uint32_t)(time_us_64() / 1000), state->last_human_ms,
                         (uint32_t)LED_DARK_AFTER_S * 1000u);
}

/* Called from core0 each time a HID report has really been handed to our PC. */
void note_hid_tx(device_t *state) {
    state->last_hid_tx_us = time_us_32();
}

/* ==================================================== *
 * ========== Update pico and keyboard LEDs  ========== *
 * ==================================================== */

void set_keyboard_leds(uint8_t requested_led_state, device_t *state) {
    static uint8_t new_led_value;

    new_led_value = requested_led_state;
    if (state->keyboard_connected) {
        if(tuh_hid_set_report(state->kbd_dev_addr,
                              state->kbd_instance,
                              0,
                              HID_REPORT_TYPE_OUTPUT,
                              &new_led_value,
                              sizeof(uint8_t)))

            state->keyboard_leds_actual[BOARD_ROLE] = requested_led_state;
    }
}

static bool onboard_led_should_be_on(device_t *state) {
    if (leds_dark(state))
        return false;

    /* Activity mode: steady ON while this board is the active output (focus),
       OFF otherwise, and a fast flicker over that base while HID reports reach
       this board's PC (local input, the other board or COM injection; so the
       unfocused board flickers too when something is injected into its PC). */
    if (state->config.led_mode == LED_HID_ACTIVITY) {
        static bool     in_burst;
        static uint32_t burst_start;
        uint32_t now = time_us_32();
        bool focused = state->active_output == BOARD_ROLE;

        if (now - state->last_hid_tx_us >= hid_activity_window_us) {
            in_burst = false;
            return focused;
        }

        if (!in_burst) {
            in_burst    = true;
            burst_start = now;
        }
        /* Each burst starts by inverting the base state (OFF when focused, ON
           otherwise), so even a single short keypress is visible. */
        bool first_half = (((now - burst_start) / hid_flicker_half_us) & 1) == 0;
        return first_half ? !focused : focused;
    }

    if (state->active_output != BOARD_ROLE)
        return false;

    uint64_t inactivity = time_us_64() - state->last_activity[BOARD_ROLE];

    switch (state->config.led_mode) {
        case LED_SHORT_IDLE:
            return inactivity < short_idle_timeout_us;

        case LED_LONG_IDLE:
            return inactivity < long_idle_timeout_us;

        case LED_STATUS_ONLY:
        case LED_DISABLED:
            return false;

        case LED_ACTIVE_OUTPUT:
        default:
            return true;
    }
}

static void update_onboard_led(device_t *state) {
    bool desired_led_state = onboard_led_should_be_on(state);

    if (state->onboard_led_state != desired_led_state) {
        state->onboard_led_state = desired_led_state;
        gpio_put(GPIO_LED_PIN, state->onboard_led_state);
    }
}

void restore_leds(device_t *state) {
    state->onboard_led_state = onboard_led_should_be_on(state);
    gpio_put(GPIO_LED_PIN, state->onboard_led_state);

    /* Light up appropriate keyboard leds (if it's connected locally) */
    if (state->keyboard_connected) {
        uint8_t leds = state->keyboard_leds_desired[state->active_output];
        set_keyboard_leds(leds, state);
    }
}

uint8_t toggle_led(void) {
    /* Dark room: stays off, and so do the keyboard LEDs that mirror a blink */
    uint8_t new_led_state = global_state.led_dark.dark ? 0 : gpio_get(GPIO_LED_PIN) ^ 1;

    if (global_state.config.led_mode != LED_DISABLED)
        gpio_put(GPIO_LED_PIN, new_led_state);

    return new_led_state;
}

void blink_led(device_t *state) {
    /* Since LEDs might be ON previously, we go OFF, ON, OFF, ON, OFF */
    state->blinks_left     = 5;
    state->last_led_change = time_us_32();
}

void led_sync_task(device_t *state) {
    /* Don't fight an ongoing status blink sequence */
    if (state->blinks_left == 0)
        update_onboard_led(state);

    /* Check if keyboard LEDs need to be updated */
    if (state->keyboard_connected) {
        uint8_t desired_leds = state->keyboard_leds_desired[state->active_output];

        if (state->keyboard_leds_actual[BOARD_ROLE] != desired_leds)
            set_keyboard_leds(desired_leds, state);
    }
}

void led_blinking_task(device_t *state) {
    const int blink_interval_us = 80000; /* 80 ms off, 80 ms on */
    static uint8_t leds;

    /* If there is no more blinking to be done, exit immediately */
    if (state->blinks_left == 0)
        return;

    /* We have some blinks left to do, check if they are due, exit if not */
    if ((time_us_32()) - state->last_led_change < blink_interval_us)
        return;

    /* Toggle the LED state */
    uint8_t new_led_state = toggle_led();

    /* Also keyboard leds (if it's connected locally) since on-board leds are not visible */
    leds = new_led_state * 0x07; /* Numlock, capslock, scrollock */

    if (state->keyboard_connected)
        set_keyboard_leds(leds, state);

    /* Decrement the counter and update the last-changed timestamp */
    state->blinks_left--;
    state->last_led_change = time_us_32();

    /* Restore LEDs in the last pass */
    if (state->blinks_left == 0)
        restore_leds(state);
}

/* 100 Hz onboard LED refresh, only in activity mode: the 30 Hz led_sync_task is
   too coarse for a 10 Hz flicker, and it also retries keyboard LED reports,
   which must not run faster. */
void led_activity_task(device_t *state) {
    if (state->config.led_mode == LED_HID_ACTIVITY && state->blinks_left == 0)
        update_onboard_led(state);
}
