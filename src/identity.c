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
#include "tusb.h"

#define IDENTITY_LANGID    0x0409
#define IDENTITY_SER_LEN   ((uint16_t)sizeof(usb_identity_t))

/* Convert a USB UTF-16LE string descriptor to a NUL-terminated ASCII string.
   Non-ASCII code points are replaced by '?'. dst must hold USB_IDENTITY_STR_LEN
   bytes. `received` is how many bytes the transfer actually returned: a device
   may claim a longer bLength than it sends. */
static void utf16_desc_to_ascii(const uint16_t *desc, uint32_t received, char *dst) {
    /* desc[0] low byte = bLength (header + payload) in bytes; descriptor type is desc[0] high byte */
    uint32_t total_len = (uint8_t)(desc[0] & 0xFF);
    if (total_len > received)
        total_len = received;
    uint32_t char_count = (total_len >= 2) ? (total_len - 2) / 2 : 0;

    if (char_count > USB_IDENTITY_STR_LEN - 1)
        char_count = USB_IDENTITY_STR_LEN - 1;

    uint8_t out = 0;
    for (uint32_t i = 0; i < char_count; i++) {
        uint16_t ch = desc[1 + i];
        /* Keep printable ASCII only; the device-side string descriptor is ASCII anyway */
        dst[out++] = (ch >= 0x20 && ch < 0x7F) ? (char)ch : '?';
    }
    dst[out] = '\0';
}

void identity_init(device_t *state) {
    if (state->config.clone_usb_identity && state->config.stored_identity.valid
        && state->config.stored_identity.magic == USB_IDENTITY_MAGIC) {
        state->present_identity = state->config.stored_identity;
    } else {
        memset(&state->present_identity, 0, sizeof(state->present_identity));
    }
}

/* present_identity is written on core1 (capture, UART sync) and read on core0
   (USB descriptor callbacks). Seqlock: the writer makes identity_seq odd while
   it writes, the reader copies and retries if the sequence moved. The even
   value also serves as the identity's generation (see the re-enumeration). */
static volatile uint32_t identity_seq;
static volatile uint32_t identity_served_seq; /* generation the host last read */

/* core0: a consistent copy of present_identity; false while it is being written
   (after a few tries), the caller then uses the static identity this once. */
static bool identity_snapshot(device_t *state, usb_identity_t *out) {
    for (int attempt = 0; attempt < 4; attempt++) {
        uint32_t seq = identity_seq;
        __sync_synchronize();
        if (seq & 1)
            continue;
        *out = state->present_identity;
        __sync_synchronize();
        if (identity_seq == seq)
            return true;
    }
    return false;
}

const usb_identity_t *identity_to_present(device_t *state) {
    /* Only core0 (descriptor callbacks) calls this: one snapshot buffer. */
    static usb_identity_t snapshot;

    if (state->config_mode_active || !state->config.clone_usb_identity)
        return NULL;

    if (!identity_snapshot(state, &snapshot))
        return NULL;

    if (snapshot.valid && snapshot.magic == USB_IDENTITY_MAGIC)
        return &snapshot;

    return NULL;
}

void identity_note_served(void) {
    identity_served_seq = identity_seq;
}

void identity_request_capture(device_t *state, uint8_t dev_addr) {
    if (!state->config.clone_usb_identity || state->config_mode_active)
        return;

    /* Only one capture in flight; first keyboard wins until it is processed. */
    if (state->identity_capture_addr == 0)
        state->identity_capture_addr = dev_addr;
}

/* Store a freshly built identity as the one to present, persist it, and schedule
   a re-enumeration so the local host re-reads the descriptors. */
static void apply_identity(device_t *state, const usb_identity_t *id) {
    /* Ignore no-op updates to avoid needless re-enumeration / flash wear. */
    if (memcmp(&state->present_identity, id, sizeof(*id)) == 0)
        return;

    /* Publish for the other core (seqlock, see identity_snapshot). */
    identity_seq++;
    __sync_synchronize();
    state->present_identity = *id;
    __sync_synchronize();
    identity_seq++;

    state->config.stored_identity = *id;
    save_config(state);

    state->identity_reenum_pending = true;
}

/* --- Asynchronous identity capture ------------------------------------------
 * The descriptor reads are done with the non-blocking TinyUSB API and advanced
 * from completion callbacks, so core1's loop is never stalled (a device that
 * stops responding can no longer trip the watchdog). Flash is written only from
 * the task context (capture_finish), never from a USB callback. A single capture
 * runs at a time, driven on core1, so module-static state is safe.
 *
 * The capture starts from the HID mount callback, while TinyUSB may still be
 * configuring the device's other interfaces on the single control pipe: a read
 * that can't start yet is retried on the next tick. A string the device doesn't
 * have (index 0) is skipped. A capture that can't complete is dropped, never
 * applied: a partial record would overwrite the good one in flash. */
enum { CAP_IDLE = 0, CAP_DEVICE, CAP_MFR, CAP_PROD, CAP_SER, CAP_DONE, CAP_FAILED };

#define CAPTURE_TIMEOUT_US 2000000u /* give up on a capture after 2 s */

static volatile uint8_t cap_phase = CAP_IDLE;
static volatile bool    cap_need_kick; /* the current phase's read must be (re)started */
static uint8_t  cap_addr;
static uint64_t cap_start_us;
static usb_identity_t cap_id;
static uint8_t  cap_str_index[3];  /* iManufacturer, iProduct, iSerialNumber */
static uint8_t  cap_gen;           /* tags each capture's transfers (user_data) */
static uint16_t cap_buf[64]; /* holds the device descriptor or one string descriptor */

static void capture_cb(tuh_xfer_t *xfer);

/* Next string phase after `phase` that the device actually has, or CAP_DONE. */
static uint8_t next_phase(uint8_t phase) {
    for (uint8_t p = (uint8_t)(phase + 1); p <= CAP_SER; p++)
        if (cap_str_index[p - CAP_MFR] != 0)
            return p;
    return CAP_DONE;
}

/* Start the read for the current phase; if the control pipe is busy, leave
   cap_need_kick set so the task retries on its next tick. */
static void capture_kick(void) {
    bool started = false;
    memset(cap_buf, 0, sizeof(cap_buf));

    switch (cap_phase) {
        case CAP_DEVICE:
            started = tuh_descriptor_get_device(cap_addr, cap_buf, sizeof(tusb_desc_device_t),
                                                capture_cb, cap_gen);
            break;
        case CAP_MFR:
            started = tuh_descriptor_get_manufacturer_string(cap_addr, IDENTITY_LANGID,
                                                             cap_buf, sizeof(cap_buf), capture_cb, cap_gen);
            break;
        case CAP_PROD:
            started = tuh_descriptor_get_product_string(cap_addr, IDENTITY_LANGID,
                                                        cap_buf, sizeof(cap_buf), capture_cb, cap_gen);
            break;
        case CAP_SER:
            started = tuh_descriptor_get_serial_string(cap_addr, IDENTITY_LANGID,
                                                       cap_buf, sizeof(cap_buf), capture_cb, cap_gen);
            break;
        default:
            started = true; /* nothing to read */
            break;
    }

    cap_need_kick = !started;
}

/* Move to the next phase and start its read (or finish). */
static void capture_advance(uint8_t phase) {
    cap_phase = phase;
    if (phase == CAP_DONE)
        return;
    capture_kick();
}

static void capture_cb(tuh_xfer_t *xfer) {
    /* A late completion from an aborted capture must not feed the current one. */
    if (xfer->user_data != cap_gen || xfer->daddr != cap_addr)
        return;

    bool ok = (xfer->result == XFER_RESULT_SUCCESS);

    switch (cap_phase) {
        case CAP_DEVICE: {
            /* Without the device descriptor there is nothing reliable to clone. */
            if (!ok || xfer->actual_len < sizeof(tusb_desc_device_t)) {
                cap_phase = CAP_FAILED;
                break;
            }
            const tusb_desc_device_t *dev = (const tusb_desc_device_t *)cap_buf;
            cap_id.bcd       = dev->bcdDevice;
            cap_str_index[0] = dev->iManufacturer;
            cap_str_index[1] = dev->iProduct;
            cap_str_index[2] = dev->iSerialNumber;
            capture_advance(next_phase(CAP_DEVICE));
            break;
        }
        case CAP_MFR:
        case CAP_PROD:
        case CAP_SER: {
            /* A string the device refuses (STALL) stays empty, like a missing one;
               any other failure (timeout, bus error) drops the whole capture
               rather than persisting a wrongly empty string. */
            if (!ok && xfer->result != XFER_RESULT_STALLED) {
                cap_phase = CAP_FAILED;
                break;
            }
            char *dst = cap_phase == CAP_MFR  ? cap_id.manufacturer
                      : cap_phase == CAP_PROD ? cap_id.product
                                              : cap_id.serial;
            if (ok && (cap_buf[0] & 0xFF) >= 2)
                utf16_desc_to_ascii(cap_buf, xfer->actual_len, dst);
            capture_advance(next_phase(cap_phase));
            break;
        }
        default:
            break; /* late callback of an aborted capture */
    }
}

/* The board whose keyboard identity both outputs present: the one with a
   keyboard; A when both have one (e.g. a mouse receiver on B that also exposes
   a keyboard interface). Applied on both ends, so the two captures never fight
   (crossing pushes, flash writes and re-enumerations on every boot). */
static bool peer_has_keyboard(device_t *state) {
    return (state->peer_present_flags & PRESENCE_KBD) != 0;
}

static bool is_identity_source(device_t *state) {
    return state->keyboard_connected && (!peer_has_keyboard(state) || BOARD_ROLE == OUTPUT_A);
}

static void capture_finish(device_t *state) {
    cap_id.magic = USB_IDENTITY_MAGIC;
    cap_id.valid = 1;

    /* B with A also holding a keyboard: A's identity wins, ours is dropped. */
    if (!peer_has_keyboard(state) || BOARD_ROLE == OUTPUT_A) {
        apply_identity(state, &cap_id);

        /* Share it with the other board so both outputs match. */
        state->identity_push_offset  = 0;
        state->identity_push_pending = true;
    }

    state->identity_capture_addr = 0;
    cap_phase = CAP_IDLE;
}

static void capture_abort(device_t *state) {
    cap_phase     = CAP_IDLE;
    cap_need_kick = false;
    state->identity_capture_addr = 0;
}

void identity_capture_task(device_t *state) {
    if (state->identity_capture_addr == 0)
        return;

    /* A capture finished (in a callback): apply it here, in task context. */
    if (cap_phase == CAP_DONE) {
        capture_finish(state);
        return;
    }

    if (cap_phase == CAP_FAILED) {
        capture_abort(state);
        return;
    }

    /* A capture is in flight (async): wait for it, but give up if it doesn't
       complete (device gone, pipe never free), so the feature can't get stuck.
       A late callback then hits the default case. */
    if (cap_phase != CAP_IDLE) {
        if (time_us_64() - cap_start_us > CAPTURE_TIMEOUT_US) {
            capture_abort(state);
            return;
        }
        if (cap_need_kick)
            capture_kick(); /* the control pipe was busy: try again */
        return;
    }

    /* Start a new capture: VID/PID are available without a transfer. */
    uint16_t vid = 0, pid = 0;
    if (!tuh_vid_pid_get(state->identity_capture_addr, &vid, &pid)) {
        state->identity_capture_addr = 0;
        return;
    }

    memset(&cap_id, 0, sizeof(cap_id));
    memset(cap_str_index, 0, sizeof(cap_str_index));
    cap_id.vid   = vid;
    cap_id.pid   = pid;
    cap_addr     = state->identity_capture_addr;
    cap_start_us = time_us_64();
    cap_gen++;

    capture_advance(CAP_DEVICE);
}

/* 16-bit fingerprint of the identity this board presents, carried by the 1 Hz
   heartbeat so the other board can tell whether both outputs match.
   0 = this board doesn't take part (cloning off, config mode; an older firmware
   also sends 0), 0xFFFF = no identity yet. */
uint16_t identity_fingerprint(device_t *state) {
    if (!state->config.clone_usb_identity || state->config_mode_active)
        return 0;
    if (!state->present_identity.valid || state->present_identity.magic != USB_IDENTITY_MAGIC)
        return 0xFFFF;

    uint32_t crc = 0xFFFFFFFF;
    const uint8_t *raw = (const uint8_t *)&state->present_identity;
    for (size_t i = 0; i < sizeof(usb_identity_t); i++)
        crc = crc32_iter(crc, raw[i]);

    uint16_t fp = (uint16_t)(crc ^ (crc >> 16));
    return (fp == 0 || fp == 0xFFFF) ? 0x5A5A : fp;
}

/* Heartbeat from the other board: if its identity differs from ours and we are
   the source (the board the keyboard is plugged into; A if both have one), push
   ours again. Recovers a lost chunk, or a board that was off or rebooted. */
void identity_check_peer(device_t *state, uint16_t peer_fingerprint) {
    if (peer_fingerprint == 0)
        return; /* the other board doesn't take part */
    if (!is_identity_source(state) || state->identity_capture_addr != 0)
        return;

    uint16_t mine = identity_fingerprint(state);
    if (mine == 0 || mine == 0xFFFF || mine == peer_fingerprint)
        return;

    if (!state->identity_push_pending) {
        state->identity_push_offset  = 0;
        state->identity_push_pending = true;
    }
}

void identity_send_task(device_t *state) {
    if (!state->identity_push_pending)
        return;

    if (queue_is_full(&state->uart_tx_queue))
        return;

    /* Snapshot the record when a push starts: an identity applied mid-push
       must not mix into the chunks already sent. */
    static usb_identity_t tx;
    if (state->identity_push_offset == 0)
        tx = state->present_identity;

    const uint8_t *raw = (const uint8_t *)&tx;
    uint16_t offset    = state->identity_push_offset;

    uint8_t len = IDENTITY_CHUNK_BYTES;
    if (offset + len > IDENTITY_SER_LEN)
        len = (uint8_t)(IDENTITY_SER_LEN - offset);

    uint8_t data[PACKET_DATA_LENGTH] = {0};
    data[0] = (uint8_t)offset;
    data[1] = len;
    memcpy(&data[2], raw + offset, len);
    queue_packet(data, IDENTITY_SYNC_MSG, PACKET_DATA_LENGTH);

    state->identity_push_offset += len;
    if (state->identity_push_offset >= IDENTITY_SER_LEN)
        state->identity_push_pending = false;
}

void handle_identity_sync_msg(uart_packet_t *packet, device_t *state) {
    /* In config mode the descriptors don't use it anyway, and the re-enumeration
       would drop the web config / disk session on this PC. */
    if (!state->config.clone_usb_identity || state->config_mode_active)
        return;

    /* The source keeps its own keyboard's identity (see is_identity_source). */
    if (is_identity_source(state))
        return;

    uint8_t offset = packet->data[0];
    uint8_t len    = packet->data[1];

    /* Strict bounds: reject anything that would write outside the buffer. */
    if (len == 0 || len > IDENTITY_CHUNK_BYTES || offset >= IDENTITY_SER_LEN
        || (uint16_t)offset + len > IDENTITY_SER_LEN)
        return;

    /* Chunks are expected in order; a gap or restart resets the reassembly. */
    if (offset == 0)
        state->identity_rx_len = 0;
    if (offset != state->identity_rx_len)
        return;

    memcpy(&state->identity_rx_buf[offset], &packet->data[2], len);
    state->identity_rx_len = offset + len;

    if (state->identity_rx_len < IDENTITY_SER_LEN)
        return;

    /* Full record received: validate before applying. */
    usb_identity_t incoming;
    memcpy(&incoming, state->identity_rx_buf, sizeof(incoming));
    state->identity_rx_len = 0;

    if (incoming.magic != USB_IDENTITY_MAGIC || !incoming.valid)
        return;

    /* Guarantee NUL termination regardless of what arrived over the wire. */
    incoming.manufacturer[USB_IDENTITY_STR_LEN - 1] = '\0';
    incoming.product[USB_IDENTITY_STR_LEN - 1]      = '\0';
    incoming.serial[USB_IDENTITY_STR_LEN - 1]       = '\0';

    apply_identity(state, &incoming);
}

void identity_reenumerate_task(device_t *state) {
    /* Simple two-phase state machine driven by the task scheduler. phase lives
       across calls; timing uses the microsecond clock so we never block. */
    static uint8_t phase = 0;
    static uint64_t deadline = 0;

    switch (phase) {
        case 0:
            if (!state->identity_reenum_pending)
                return;
            /* Only bounce the link once the host has enumerated us; until then
               keep the request (the host may be mid-enumeration with the old
               descriptor). */
            if (!tud_mounted())
                return;
            /* The host already read the current identity (it enumerated after
               the change): nothing to refresh. */
            if (identity_served_seq == identity_seq) {
                state->identity_reenum_pending = false;
                return;
            }
            tud_disconnect();
            deadline = time_us_64() + 120000; /* hold disconnect ~120 ms */
            phase = 1;
            break;

        case 1:
            if (time_us_64() < deadline)
                return;
            tud_connect();
            state->identity_reenum_pending = false;
            phase = 0;
            break;
    }
}
