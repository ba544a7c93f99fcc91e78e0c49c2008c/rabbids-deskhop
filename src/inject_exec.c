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

/* Executor for the COM-port injection feature: reads command lines from the CDC
 * (serial) interface, parses them with the pure inject.c parser, expands them
 * into timed HID "steps", and emits those either to this board's own PC
 * (target local) or to the other PC over UART (target remote), where the
 * existing KEYBOARD/MOUSE_REPORT_MSG handlers inject them. Compiled as a no-op
 * unless the board is built with DH_INJECT (so the target board stays HID-only).
 */

#include "main.h"

#ifdef DH_INJECT

/* Both DH_INJECT and DH_DEBUG_CDC_FLASH want to own tud_cdc_rx_cb() (defined
   below and in usb.c respectively). They are independent build options, so
   enabling both would yield two strong definitions and a link error. Fail
   loudly at compile time instead — they are mutually exclusive by design. */
#ifdef DH_DEBUG_CDC_FLASH
#error "DH_INJECT and DH_DEBUG_CDC_FLASH both define tud_cdc_rx_cb; enable only one"
#endif

/* DH_DEBUG prints debug text on the same CDC port, from both cores: it would
   interleave with the line protocol (replies, evt lines) and corrupt it. */
#ifdef DH_DEBUG
#error "DH_INJECT and DH_DEBUG share the CDC port; enable only one"
#endif

#include "inject.h"

#include <pico/bootrom.h>
#include <pico/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Bumped when a line is refused for backpressure (queue full) or because it was
   too long; surfaced by /status so an operator/script can see dropped input. */
static uint32_t dropped_lines;

/* 2: /bootsel, ver=/peer_ver= in /status, fw= in /version */
#define INJECT_PROTO_VERSION 2
#define INJECT_CDC_ITF       0        /* the single CDC/COM interface */
#define PEER_LINK_TIMEOUT_US 3000000ULL /* heartbeats are 1 Hz; 3 missed = link down */

/* Event stream (opt-in via /log on): asynchronous "evt ..." lines telling the
   controlling PC about physical switches and PC/keyboard/mouse presence. Off by
   default so the port stays strict request/response unless the client asks. */
static bool   log_enabled;
static int8_t log_last_output = -1; /* -1 = unknown: forces a snapshot on enable */
static int8_t log_last_pc_a = -1, log_last_pc_b = -1;
static int8_t log_last_kbd = -1, log_last_mouse = -1;
static int8_t log_last_link = -1;

static bool peer_link_up(void) {
    /* Written on core1 (heartbeat handler), read here on core0. Snapshot it
       before sampling the clock: a heartbeat landing in between would otherwise
       make `now - seen` wrap to a huge value and flap the link to "down". (A torn
       64-bit read, two 32-bit loads on the M0+, can still flap it once, and only
       when a heartbeat lands on a 2^32 us boundary: every ~71 min at worst.) */
    uint64_t seen = global_state.peer_last_seen;
    uint64_t now  = time_us_64();

    /* seen == 0 means no heartbeat has ever arrived; don't let the
       zero-initialized value read as a fresh heartbeat during early uptime. */
    if (seen == 0)
        return false;
    if (seen > now)
        return true; /* raced with a fresh heartbeat (or torn read): treat as fresh */
    return (now - seen) < PEER_LINK_TIMEOUT_US;
}

/* PC presence on a given output as a tri-state: our own side is known directly,
   the peer side comes from its heartbeat and is only trustworthy while the link
   is up. Shared by /status and the event stream so the two never disagree
   (0 = down, 1 = up, 2 = unknown: peer port while the link is down). */
#define PC_DOWN    0
#define PC_UP      1
#define PC_UNKNOWN 2
static uint8_t pc_state(uint8_t port) {
    if (port == global_state.board_role)
        return global_state.tud_connected ? PC_UP : PC_DOWN;
    if (!peer_link_up())
        return PC_UNKNOWN;
    return (global_state.peer_present_flags & PRESENCE_PC) ? PC_UP : PC_DOWN;
}

/* A keyboard / mouse is "at the input" if either board hosts one. */
static bool any_kbd(void) {
    return global_state.keyboard_connected
        || (peer_link_up() && (global_state.peer_present_flags & PRESENCE_KBD));
}
static bool any_mouse(void) {
    return global_state.mouse_connected
        || (peer_link_up() && (global_state.peer_present_flags & PRESENCE_MOUSE));
}

#define STEP_KBD   0
#define STEP_MOUSE 1
#define STEP_DELAY 2

#define INJECT_RING    256   /* max queued low-level steps */
#define INJECT_LINEBUF 128   /* max command line length */
#define INTER_STEP_US  4000  /* spacing between emitted HID reports (~250/s) */

/* Worst-case low-level steps any single command line can expand into: a `type`
   taps each character (press+release). No line may need more, so if this many
   slots are free the whole line fits and expansion is never truncated mid-way
   (which could leave a key/modifier pressed but never released). */
#define INJECT_MAX_STEPS_PER_LINE (2 * (INJECT_MAX_TEXT - 1))

typedef struct {
    uint8_t kind;
    uint8_t target;
    union {
        hid_keyboard_report_t kbd;
        mouse_report_t        mouse;
        uint32_t              delay_ms;
    } u;
} inject_step_t;

static inject_step_t ring[INJECT_RING];
static uint16_t ring_head, ring_tail;
static uint64_t inject_gate_us;
static uint8_t  cur_target = INJECT_TARGET_REMOTE;

static char     linebuf[INJECT_LINEBUF];
static uint16_t linelen;
static bool     line_overflow; /* true once a line exceeded the buffer */

/* Set on core1 when the output switches (both PCs then get an all-released
   report from release_all_keys), consumed on core0 by the injector. */
static volatile bool output_switched;

/* Keyboard keys/modifiers and mouse buttons currently held across sequence
   steps (expansion-time baseline). Emitted reports are absolute, so the host
   state follows this. */
static uint8_t held_mod;
static uint8_t held_keys[6];
static uint8_t held_btn;

static bool ring_push(const inject_step_t *s) {
    uint16_t next = (uint16_t)((ring_head + 1) % INJECT_RING);
    if (next == ring_tail)
        return false; /* full: drop (the line was too long for the queue) */
    ring[ring_head] = *s;
    ring_head = next;
    return true;
}

/* Number of free slots in the ring (capacity is INJECT_RING - 1). */
static uint16_t ring_free(void) {
    return (uint16_t)((ring_tail - ring_head - 1 + INJECT_RING) % INJECT_RING);
}

/* Number of steps currently queued (pending emission). */
static uint16_t ring_count(void) {
    return (uint16_t)((ring_head - ring_tail + INJECT_RING) % INJECT_RING);
}

static bool ring_pop(inject_step_t *s) {
    if (ring_tail == ring_head)
        return false;
    *s = ring[ring_tail];
    ring_tail = (uint16_t)((ring_tail + 1) % INJECT_RING);
    return true;
}

/* Queue a keyboard report for the given absolute modifier + key set. */
static void emit_kbd(uint8_t modifier, const uint8_t keys[6]) {
    inject_step_t s = {.kind = STEP_KBD, .target = cur_target};
    s.u.kbd.modifier = modifier;
    for (int i = 0; i < 6; i++)
        s.u.kbd.keycode[i] = keys[i];
    ring_push(&s);
}

static void keys_add(uint8_t keys[6], uint8_t kc) {
    if (kc == 0)
        return;
    for (int i = 0; i < 6; i++)
        if (keys[i] == kc)
            return; /* already held */
    for (int i = 0; i < 6; i++)
        if (keys[i] == 0) {
            keys[i] = kc;
            return;
        }
    /* 6-key rollover full: drop silently */
}

static void keys_remove(uint8_t keys[6], uint8_t kc) {
    for (int i = 0; i < 6; i++)
        if (keys[i] == kc)
            keys[i] = 0;
}

/* Emit a momentary chord on top of the held baseline, then return to baseline. */
static void tap_chord(uint8_t modifier, uint8_t keycode) {
    uint8_t tmp[6];
    memcpy(tmp, held_keys, sizeof(tmp));
    keys_add(tmp, keycode);
    emit_kbd(held_mod | modifier, tmp);
    emit_kbd(held_mod, held_keys); /* release just the tapped keys/mods */
}

static void push_mouse(uint8_t mode, uint8_t buttons, int16_t x, int16_t y, int8_t wheel) {
    inject_step_t s = {.kind = STEP_MOUSE, .target = cur_target};
    s.u.mouse.mode    = mode;
    s.u.mouse.buttons = buttons;
    s.u.mouse.x       = x;
    s.u.mouse.y       = y;
    s.u.mouse.wheel   = wheel;
    ring_push(&s);
}

static void push_delay(uint32_t ms) {
    inject_step_t s = {.kind = STEP_DELAY, .target = cur_target};
    s.u.delay_ms = ms;
    ring_push(&s);
}

/* Momentarily press extra modifiers on top of the held keyboard baseline
   (for a click/scroll/drag with modifiers held), returning to baseline. */
static void mods_press(uint8_t mods) {
    if (mods)
        emit_kbd(held_mod | mods, held_keys);
}
static void mods_release(uint8_t mods) {
    if (mods)
        emit_kbd(held_mod, held_keys);
}

static bool held_keys_any(void) {
    for (int i = 0; i < 6; i++)
        if (held_keys[i])
            return true;
    return false;
}

static void clear_held(void) {
    held_mod = 0;
    held_btn = 0;
    memset(held_keys, 0, sizeof(held_keys));
}

/* Queue an all-released keyboard and mouse report for the current target. */
static void release_held(void) {
    clear_held();
    emit_kbd(0, held_keys);           /* release all keys */
    push_mouse(RELATIVE, 0, 0, 0, 0); /* release all mouse buttons */
}

/* /abort: drop everything queued (a long delay included) and release keys and
   buttons on both PCs right away, bypassing the queue. */
static bool abort_release_pending;

/* Queue the /abort releases once every queue has room (a full queue would drop
   them silently); retried from inject_task until done. */
static void abort_release_try(device_t *state) {
    if (!abort_release_pending)
        return;
    if (queue_is_full(&state->kbd_queue) || queue_is_full(&state->mouse_queue)
        || queue_get_level(&state->uart_tx_queue) + 2 > UART_QUEUE_LENGTH)
        return;

    hid_keyboard_report_t kbd = {0};
    mouse_report_t mouse      = {.mode = RELATIVE};

    queue_kbd_report(&kbd, state);
    queue_mouse_report(&mouse, state);
    queue_packet((uint8_t *)&kbd, KEYBOARD_REPORT_MSG, KBD_REPORT_LENGTH);
    queue_packet((uint8_t *)&mouse, MOUSE_REPORT_MSG, MOUSE_REPORT_LENGTH);
    abort_release_pending = false;
}

static void inject_abort(device_t *state) {
    ring_tail      = ring_head;
    inject_gate_us = 0;
    clear_held();

    abort_release_pending = true;
    abort_release_try(state);
}

/* /bootsel: reboot this board (A, the only one with a COM port) into the ROM USB
   bootloader so the controlling PC can copy a new .uf2, without touching the
   board. Two steps against a slip: "/bootsel" answers a one-time code valid
   BOOTSEL_CODE_US, "/bootsel <code>" then reboots. Board B is reached by the
   usual cross-board copy once A runs a newer version. Compile-time kill-switch:
   DISABLE_FW_UPGRADE. */
#define BOOTSEL_CODE_US  10000000ULL /* the code expires after 10 s */
#define BOOTSEL_DELAY_US 300000ULL   /* let "ok" and the abort releases leave first */
#define BOOTSEL_MAX_US   1500000ULL  /* never wait longer than this for queues to drain */
#define BOOTSEL_COPY_GUARD_US 3000000ULL /* a firmware byte served this recently = copy ongoing */

static bool meta_eq(const char *a, const char *lit); /* control-plane word match, below */

static uint32_t bootsel_code;
static uint64_t bootsel_code_expiry;
static uint64_t bootsel_at; /* 0 = no reboot scheduled */

static void meta_bootsel(uint8_t itf, const char *arg) {
    char line[48];
    uint64_t now = time_us_64();

    if (DISABLE_FW_UPGRADE) {
        tud_cdc_n_write_str(itf, "err bootsel: disabled at build time (DISABLE_FW_UPGRADE)\r\n");
        return;
    }
    if (global_state.fw.upgrade_in_progress) {
        tud_cdc_n_write_str(itf, "err bootsel: firmware copy from the other board in progress\r\n");
        return;
    }
    /* B copying OUR image: cutting it would leave B with a half-written flash */
    if (global_state.fw_served_at != 0 && now - global_state.fw_served_at < BOOTSEL_COPY_GUARD_US) {
        tud_cdc_n_write_str(itf, "err bootsel: the other board is copying this firmware, retry when peer_ver=ver\r\n");
        return;
    }

    while (*arg == ' ' || *arg == '\t')
        arg++;

    /* B reachable and still on an older version: its copy is about to start (next
       heartbeat). Refused unless "/bootsel <code> force" (B never copying, e.g.
       DISABLE_FW_UPGRADE on B). */
    bool copy_due = peer_link_up() && global_state.peer_fw_version != 0
                    && global_state.peer_fw_version < global_state._running_fw.version;

    if (*arg == '\0' || *arg == '\r') {
        do {
            bootsel_code = get_rand_32();
        } while (bootsel_code == 0);
        bootsel_code_expiry = now + BOOTSEL_CODE_US;
        snprintf(line, sizeof(line), "bootsel confirm %08lx\r\n", (unsigned long)bootsel_code);
        tud_cdc_n_write_str(itf, line);
        return;
    }

    char *end;
    unsigned long code = strtoul(arg, &end, 16);
    bool valid = bootsel_code != 0 && now < bootsel_code_expiry && end != arg
                 && (*end == '\0' || *end == '\r' || *end == ' ') && (uint32_t)code == bootsel_code;
    bootsel_code = 0; /* one try per code */

    if (!valid) {
        tud_cdc_n_write_str(itf, "err bootsel: bad or expired code (send /bootsel again)\r\n");
        return;
    }

    while (*end == ' ' || *end == '\t')
        end++;
    if (copy_due && !meta_eq(end, "force")) {
        tud_cdc_n_write_str(itf, "err bootsel: the other board has not copied this firmware yet (peer_ver<ver), "
                                 "retry later or add 'force'\r\n");
        return;
    }

    /* Nothing must stay pressed on either PC while we are gone */
    inject_abort(&global_state);
    bootsel_at = now + BOOTSEL_DELAY_US;
    tud_cdc_n_write_str(itf, "ok\r\n");
}

static void bootsel_task(device_t *state) {
    uint64_t now = time_us_64();
    if (bootsel_at == 0 || now < bootsel_at)
        return;
    /* The releases must have left for both PCs (local HID queue, UART to B) */
    bool drained = !abort_release_pending && queue_is_empty(&state->uart_tx_queue)
                   && queue_is_empty(&state->kbd_queue) && queue_is_empty(&state->mouse_queue);
    if (abort_release_pending)
        abort_release_try(state);
    if (!drained && now < bootsel_at + BOOTSEL_MAX_US)
        return;
    reset_usb_boot(1 << PICO_DEFAULT_LED_PIN, 0);
}

/* Called on core1 (set_active_output / handle_output_select_msg). */
void inject_note_output_switch(void) {
    output_switched = true;
}

/* An output switch released the keyboard on both PCs (release_all_keys): forget
   the held keys/modifiers, or the next step would press them again. Mouse
   buttons are NOT released by a switch, so held_btn stays (release_all or
   /abort still release them). Runs on core0. */
static void sync_output_switch(void) {
    if (output_switched) {
        output_switched = false;
        held_mod = 0;
        memset(held_keys, 0, sizeof(held_keys));
    }
}

/* The PC the current target designates. */
static uint8_t target_output(void) {
    return cur_target == INJECT_TARGET_LOCAL ? global_state.board_role
                                             : (global_state.board_role == OUTPUT_A ? OUTPUT_B : OUTPUT_A);
}

/* Strict key routing (key_routing.conf): a command that would press a key or a
   modifier reserved to the other PC is refused whole, before anything is
   queued. Mouse moves and buttons aren't routed; their modifiers are. */
static bool cmd_respects_routing(const inject_cmd_t *c) {
    const route_rules_t *rules = key_routing_rules();
    uint8_t out = target_output();

    switch (c->kind) {
        case INJ_TYPE:
            for (const char *p = c->text; *p; p++) {
                uint8_t kc;
                bool shift;
                if (inject_ascii_to_hid(*p, &kc, &shift)
                    && !route_allowed(rules, out, shift ? INJECT_MOD_SHIFT : 0, kc))
                    return false;
            }
            return true;

        case INJ_KEY:
        case INJ_KEY_DOWN:
        case INJ_KEY_UP:
            return route_allowed(rules, out, c->modifier, c->keycode);

        case INJ_SHORTCUT:
            for (uint8_t i = 0; i < c->nchords; i++)
                if (!route_allowed(rules, out, c->chords[i].modifier, c->chords[i].keycode))
                    return false;
            return true;

        case INJ_CLICK:
        case INJ_DRAG:
        case INJ_SCROLL:
            return route_allowed(rules, out, c->modifier, 0);

        default:
            return true;
    }
}

/* Expand a parsed command into low-level steps. Returns false on a parse error. */
static bool inject_exec_cmd(const inject_cmd_t *c) {
    switch (c->kind) {
        case INJ_TYPE:
            for (const char *p = c->text; *p; p++) {
                uint8_t kc;
                bool shift;
                if (!inject_ascii_to_hid(*p, &kc, &shift))
                    continue; /* silently skip characters with no US-layout key */
                tap_chord(shift ? INJECT_MOD_SHIFT : 0, kc);
            }
            return true;

        case INJ_KEY:
            tap_chord(c->modifier, c->keycode);
            return true;

        case INJ_SHORTCUT:
            for (uint8_t i = 0; i < c->nchords; i++)
                tap_chord(c->chords[i].modifier, c->chords[i].keycode);
            return true;

        case INJ_KEY_DOWN:
            held_mod |= c->modifier;
            keys_add(held_keys, c->keycode);
            emit_kbd(held_mod, held_keys);
            return true;

        case INJ_KEY_UP:
            held_mod &= (uint8_t)~c->modifier;
            keys_remove(held_keys, c->keycode);
            emit_kbd(held_mod, held_keys);
            return true;

        case INJ_RELEASE_ALL:
            release_held();
            return true;

        case INJ_MOVE:
            /* Keep any held button down so a mouse_down + move composes a drag. */
            push_mouse(RELATIVE, held_btn, c->x, c->y, 0);
            return true;

        case INJ_MOVETO:
            push_mouse(ABSOLUTE, held_btn, c->x, c->y, 0);
            return true;

        case INJ_CLICK: {
            uint8_t n = c->count ? c->count : 1;
            mods_press(c->modifier);
            for (uint8_t i = 0; i < n; i++) {
                push_mouse(RELATIVE, held_btn | c->buttons, 0, 0, 0); /* press */
                push_mouse(RELATIVE, held_btn, 0, 0, 0);              /* release */
            }
            mods_release(c->modifier);
            return true;
        }

        case INJ_MOUSE_DOWN:
            held_btn |= c->buttons;
            push_mouse(RELATIVE, held_btn, 0, 0, 0);
            return true;

        case INJ_MOUSE_UP:
            held_btn &= (uint8_t)~c->buttons;
            push_mouse(RELATIVE, held_btn, 0, 0, 0);
            return true;

        case INJ_DRAG:
            mods_press(c->modifier);
            push_mouse(RELATIVE, held_btn | c->buttons, 0, 0, 0);       /* button down */
            push_mouse(RELATIVE, held_btn | c->buttons, c->x, c->y, 0); /* move held */
            push_mouse(RELATIVE, held_btn, 0, 0, 0);                    /* button up */
            mods_release(c->modifier);
            return true;

        case INJ_SCROLL:
            mods_press(c->modifier);
            push_mouse(RELATIVE, held_btn, 0, 0, (int8_t)c->y);
            mods_release(c->modifier);
            return true;

        case INJ_DELAY:
            push_delay(c->ms);
            return true;

        case INJ_TARGET:
            /* Held state is tracked for one target only: release whatever is
               held on the previous one first, or it would stay stuck there and
               the next chord would carry it to the new target. */
            if (c->target != cur_target && (held_mod || held_btn || held_keys_any()))
                release_held();
            cur_target = c->target;
            return true;

        case INJ_NONE:
            return true;

        case INJ_ERROR:
        default:
            return false;
    }
}

/* --- control plane: /help, /contract, /status, /version ---------------- */

/* Case-insensitive match of a control-command word; the word ends at the first
   space/CR or the string end, so trailing arguments are ignored. */
static bool meta_eq(const char *a, const char *lit) {
    while (*lit) {
        char ca = *a, cl = *lit;
        if (ca >= 'A' && ca <= 'Z') ca += 32;
        if (cl >= 'A' && cl <= 'Z') cl += 32;
        if (ca != cl)
            return false;
        a++; lit++;
    }
    return *a == '\0' || *a == ' ' || *a == '\t' || *a == '\r';
}

/* Human-readable command reference (the "usage contract"). */
static void meta_help(uint8_t itf) {
    tud_cdc_n_write_str(itf,
        "DeskHop COM injection commands:\r\n"
        "  type <text>                    literal ASCII (US layout)\r\n"
        "  key <chord>                    tap one chord, e.g. ctrl+alt+del\r\n"
        "  shortcut <chord> [chord...]    tap chords in order, e.g. ctrl+k ctrl+s\r\n"
        "  key_down|down <chord>          press and hold\r\n"
        "  key_up|up <chord>              release\r\n"
        "  release_all|release            release all keys and buttons\r\n"
        "  move <dx> <dy>                 relative move (-32767..32767)\r\n"
        "  moveto <x> <y>                 absolute move (0..32767)\r\n"
        "  click [button] [count] [mods]  count 1..9, mods held for the click\r\n"
        "  mouse_down|mdown [button]      hold a mouse button\r\n"
        "  mouse_up|mup [button]          release a mouse button\r\n"
        "  drag <dx> <dy> [button] [mods] press, move, release\r\n"
        "  scroll <n> [mods]              wheel, n=-127..127\r\n"
        "  delay <ms>                     wait milliseconds (0..60000)\r\n"
        "  target <local|remote>          where to inject (default remote);\r\n"
        "                                 switching releases what is held\r\n"
        "button: left|right|middle   mods: ctrl(primary) shift alt gui(win|cmd), joined with +\r\n"
        "control: /help /contract /status /version /log on|off /abort /bootsel\r\n"
        "  /abort drops the queue and releases everything on both PCs\r\n"
        "  /bootsel -> 'bootsel confirm <code>', then /bootsel <code> [force] (10 s)\r\n"
        "  reboots this board into the USB bootloader (RPI-RP2) to copy a new .uf2;\r\n"
        "  refused while the other board copies (or has yet to copy) this firmware\r\n"
        "  'ok' = queued (poll /status for drain). 'err pinned' = a key reserved\r\n"
        "  to the other PC (key_routing.conf). /log on streams events:\r\n"
        "  evt switch output=a|b | evt pc port=a|b state=up|down | evt kbd|mouse|link state=..\r\n");
}

/* Compact, machine-parsable grammar: a count line, then one line per verb. */
static void meta_contract(uint8_t itf) {
    tud_cdc_n_write_str(itf,
        "contract 15\r\n"
        "type <text>\r\n"
        "key <chord>\r\n"
        "shortcut <chord>...\r\n"
        "key_down <chord>\r\n"
        "key_up <chord>\r\n"
        "release_all\r\n"
        "move <dx> <dy>\r\n"
        "moveto <x> <y>\r\n"
        "click [button] [count] [mods]\r\n"
        "mouse_down [button]\r\n"
        "mouse_up [button]\r\n"
        "drag <dx> <dy> [button] [mods]\r\n"
        "scroll <n> [mods]\r\n"
        "delay <ms>\r\n"
        "target local|remote\r\n");
}

/* "up"/"down" for a known port, "?" for the peer port when its link is down. */
static const char *pc_token(uint8_t port) {
    switch (pc_state(port)) {
        case PC_UP:   return "up";
        case PC_DOWN: return "down";
        default:      return "?";
    }
}

/* One-line live snapshot of the injector + KVM presence state. */
static void meta_status(uint8_t itf) {
    uint8_t nkeys = 0;
    for (int i = 0; i < 6; i++)
        if (held_keys[i])
            nkeys++;

    char line[256];
    snprintf(line, sizeof(line),
             "status target=%s queued=%u held_mod=0x%02X held_keys=%u held_btn=0x%02X "
             "dropped=%lu log=%s board=%c output=%c pc_a=%s pc_b=%s kbd=%s mouse=%s link=%s "
             "ver=%u peer_ver=%u\r\n",
             cur_target == INJECT_TARGET_REMOTE ? "remote" : "local",
             (unsigned)ring_count(), (unsigned)held_mod, (unsigned)nkeys,
             (unsigned)held_btn, (unsigned long)dropped_lines,
             log_enabled ? "on" : "off",
             global_state.board_role == OUTPUT_A ? 'a' : 'b',
             global_state.active_output == OUTPUT_A ? 'a' : 'b',
             pc_token(OUTPUT_A), pc_token(OUTPUT_B),
             any_kbd() ? "up" : "down", any_mouse() ? "up" : "down",
             peer_link_up() ? "up" : "down",
             (unsigned)global_state._running_fw.version, (unsigned)global_state.peer_fw_version);
    tud_cdc_n_write_str(itf, line);
}

/* Dispatch a control line (starts with '/'). Returns true if it was one. These
   never inject and always answer, even when the injection queue is full. */
static bool inject_meta(uint8_t itf, const char *line) {
    if (*line != '/')
        return false;

    const char *c = line + 1;
    if (meta_eq(c, "help") || meta_eq(c, "?")) {
        meta_help(itf);
    } else if (meta_eq(c, "contract")) {
        meta_contract(itf);
    } else if (meta_eq(c, "status")) {
        sync_output_switch();
        meta_status(itf);
    } else if (meta_eq(c, "bootsel")) {
        meta_bootsel(itf, c + 7); /* past "bootsel" */
    } else if (meta_eq(c, "abort")) {
        inject_abort(&global_state);
        tud_cdc_n_write_str(itf, "ok\r\n");
    } else if (meta_eq(c, "log")) {
        /* /log on|off : subscribe to / silence the async event stream. */
        const char *arg = c + 3; /* past "log" */
        while (*arg == ' ' || *arg == '\t')
            arg++;
        if (meta_eq(arg, "on")) {
            log_enabled = true;
            /* Force a full snapshot on the next task tick. */
            log_last_output = log_last_pc_a = log_last_pc_b = -1;
            log_last_kbd = log_last_mouse = log_last_link = -1;
            tud_cdc_n_write_str(itf, "ok\r\n");
        } else if (meta_eq(arg, "off")) {
            log_enabled = false;
            tud_cdc_n_write_str(itf, "ok\r\n");
        } else {
            tud_cdc_n_write_str(itf, "err usage: /log on|off\r\n");
        }
    } else if (meta_eq(c, "version")) {
        char line2[48];
        snprintf(line2, sizeof(line2), "DeskHop-inject %d fw=%u\r\n", INJECT_PROTO_VERSION,
                 (unsigned)global_state._running_fw.version);
        tud_cdc_n_write_str(itf, line2);
    } else {
        tud_cdc_n_write_str(itf, "err unknown control command (try /help)\r\n");
    }
    tud_cdc_n_write_flush(itf);
    return true;
}

/* Process one finished command line. */
static void inject_handle_line(uint8_t itf) {
    linebuf[linelen] = '\0';

    /* Skip leading whitespace so control commands are recognized when indented. */
    const char *line = linebuf;
    while (*line == ' ' || *line == '\t')
        line++;

    /* Control plane (/help, /status, ...) answers locally and injects nothing. */
    if (inject_meta(itf, line)) {
        linelen = 0;
        return;
    }

    /* /bootsel accepted: nothing more is admitted until the reboot */
    if (bootsel_at != 0) {
        tud_cdc_n_write_str(itf, "err bootsel pending\r\n");
        tud_cdc_n_write_flush(itf);
        linelen = 0;
        return;
    }

    sync_output_switch();

    inject_cmd_t cmd;
    inject_parse_line(line, &cmd);

    /* Admit a command only when the whole line is guaranteed to fit, so a chord
       can never be queued with its release dropped on overflow (stuck key). If
       the queue is backed up, refuse the line ("err") instead of truncating it;
       the operator retries once the backlog drains. */
    bool ok;
    if (cmd.kind == INJ_ERROR) {
        ok = false;
    } else if (!cmd_respects_routing(&cmd)) {
        tud_cdc_n_write_str(itf, "err pinned: a key or modifier is reserved to the other PC\r\n");
        tud_cdc_n_write_flush(itf);
        linelen = 0;
        return;
    } else if (ring_free() < INJECT_MAX_STEPS_PER_LINE) {
        ok = false; /* backpressure: queue too full to admit atomically */
        dropped_lines++;
    } else {
        ok = inject_exec_cmd(&cmd);
    }

    const char *reply = ok ? "ok\r\n" : "err\r\n";
    tud_cdc_n_write_str(itf, reply);
    tud_cdc_n_write_flush(itf);

    linelen = 0;
}

/* TinyUSB callback: new bytes arrived on the CDC interface. */
void tud_cdc_rx_cb(uint8_t itf) {
    uint8_t buf[64];
    uint32_t count = tud_cdc_n_read(itf, buf, sizeof(buf));

    /* Defense in depth: never reached without a CDC interface, ignored anyway */
    if (!global_state.cdc_enabled)
        return;

    for (uint32_t i = 0; i < count; i++) {
        char ch = (char)buf[i];
        if (ch == '\n' || ch == '\r') {
            if (line_overflow) {
                /* The whole overlong line is dropped, not parsed as fragments. */
                tud_cdc_n_write_str(itf, "err\r\n");
                tud_cdc_n_write_flush(itf);
                dropped_lines++;
                line_overflow = false;
                linelen = 0;
            } else if (linelen > 0) {
                inject_handle_line(itf);
            }
        } else if (line_overflow) {
            /* Keep discarding until the newline that closes the overlong line. */
        } else if (linelen < INJECT_LINEBUF - 1) {
            linebuf[linelen++] = ch;
        } else {
            line_overflow = true; /* overlong: discard the rest of this line */
        }
    }
}

/* TinyUSB callback: DTR changed. When the client closes the port, forget its
   half-typed line and its event subscription, so the next client starts clean
   (a leftover "key_down ct" would otherwise prefix its first command). */
void tud_cdc_line_state_cb(uint8_t itf, bool dtr, bool rts) {
    (void)itf;
    (void)rts;
    if (!dtr) {
        linelen       = 0;
        line_overflow = false;
        log_enabled   = false;
    }
}

/* Emit a single-line event to the control port. */
/* Write a whole event line, but only if it fits in the TX FIFO right now, so a
   near-full FIFO never truncates a line of the line-oriented protocol. Returns
   false when it didn't fit; the caller then leaves its "last reported" cache
   untouched so the transition is retried on the next tick (lossless). */
static bool evt_emit(const char *line) {
    if (tud_cdc_n_write_available(INJECT_CDC_ITF) < strlen(line))
        return false;
    tud_cdc_n_write_str(INJECT_CDC_ITF, line);
    tud_cdc_n_write_flush(INJECT_CDC_ITF);
    return true;
}

/* When logging is on, emit an event for each change in the physical switch and
   in PC / keyboard / mouse presence. Caches the last reported value so only
   transitions are sent; a fresh /log on resets the cache and re-sends a full
   snapshot. Cheap enough to run every tick. */
static void inject_log_task(void) {
    if (!log_enabled || !tud_cdc_n_connected(INJECT_CDC_ITF))
        return;

    /* For each field: if it changed, try to emit; only advance the cache once
       the line was fully written, otherwise bail and retry next tick so no
       transition is ever dropped or truncated. */
    if ((int8_t)global_state.active_output != log_last_output) {
        if (!evt_emit(global_state.active_output == OUTPUT_A ? "evt switch output=a\r\n"
                                                             : "evt switch output=b\r\n"))
            return;
        log_last_output = (int8_t)global_state.active_output;
    }

    int8_t link = peer_link_up() ? 1 : 0;
    if (link != log_last_link) {
        if (!evt_emit(link ? "evt link state=up\r\n" : "evt link state=down\r\n"))
            return;
        log_last_link = link;
    }

    /* PC presence is tri-state (up/down/unknown) to match /status exactly. */
    int8_t a = (int8_t)pc_state(OUTPUT_A);
    if (a != log_last_pc_a) {
        if (!evt_emit(a == PC_UP   ? "evt pc port=a state=up\r\n"
                    : a == PC_DOWN ? "evt pc port=a state=down\r\n"
                                   : "evt pc port=a state=unknown\r\n"))
            return;
        log_last_pc_a = a;
    }
    int8_t b = (int8_t)pc_state(OUTPUT_B);
    if (b != log_last_pc_b) {
        if (!evt_emit(b == PC_UP   ? "evt pc port=b state=up\r\n"
                    : b == PC_DOWN ? "evt pc port=b state=down\r\n"
                                   : "evt pc port=b state=unknown\r\n"))
            return;
        log_last_pc_b = b;
    }

    int8_t k = any_kbd() ? 1 : 0;
    if (k != log_last_kbd) {
        if (!evt_emit(k ? "evt kbd state=up\r\n" : "evt kbd state=down\r\n"))
            return;
        log_last_kbd = k;
    }
    int8_t m = any_mouse() ? 1 : 0;
    if (m != log_last_mouse) {
        if (!evt_emit(m ? "evt mouse state=up\r\n" : "evt mouse state=down\r\n"))
            return;
        log_last_mouse = m;
    }
}

/* Scheduler task: emit queued steps, honoring inter-step spacing and delays. */
void inject_task(device_t *state) {
    /* No COM port on this board (B, or role not confirmed): nothing to do */
    if (!state->cdc_enabled)
        return;

    /* Reboot pending: no more steps, only the releases already queued by the abort */
    if (bootsel_at != 0) {
        bootsel_task(state);
        return;
    }
    sync_output_switch();
    abort_release_try(state);
    inject_log_task(); /* presence/switch events are not rate-limited by the step gate */

    if (time_us_64() < inject_gate_us)
        return;

    inject_step_t s;
    if (!ring_pop(&s))
        return;

    uint64_t now = time_us_64();

    switch (s.kind) {
        case STEP_DELAY:
            inject_gate_us = now + (uint64_t)s.u.delay_ms * 1000;
            break;

        case STEP_KBD:
            if (s.target == INJECT_TARGET_LOCAL)
                queue_kbd_report(&s.u.kbd, state);
            else
                queue_packet((uint8_t *)&s.u.kbd, KEYBOARD_REPORT_MSG, KBD_REPORT_LENGTH);
            inject_gate_us = now + INTER_STEP_US;
            break;

        case STEP_MOUSE:
            if (s.target == INJECT_TARGET_LOCAL)
                queue_mouse_report(&s.u.mouse, state);
            else
                queue_packet((uint8_t *)&s.u.mouse, MOUSE_REPORT_MSG, MOUSE_REPORT_LENGTH);
            inject_gate_us = now + INTER_STEP_US;
            break;
    }
}

#endif /* DH_INJECT */
