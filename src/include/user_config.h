/*
 * This file is part of DeskHop (https://github.com/hrvach/deskhop).
 * Copyright (c) 2025 Hrvoje Cavrak
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 3.
 *
 * See the file LICENSE for the full license text.
 *
 **===================================================== *
 * ==========  Keyboard LED Output Indicator  ========== *
 * ===================================================== *
 *
 * If you are willing to give up on using the keyboard LEDs for their original purpose,
 * you can use them as a convenient way to indicate which output is selected.
 *
 * KBD_LED_AS_INDICATOR set to 0 will use the keyboard LEDs as normal.
 * KBD_LED_AS_INDICATOR set to 1 will use the Caps Lock LED as indicator.
 *
 * */

#define KBD_LED_AS_INDICATOR 0

/**===================================================== *
 * ==========  Cross-device firmware upgrade  ========== *
 * ===================================================== *
 *
 * DeskHop can copy firmware from one board to the other over the UART link
 * (e.g. when you flash board A and it propagates the update to board B).
 *
 * If you never use this and want to harden the device against a compromised
 * board triggering the other into BOOTSEL / a firmware copy, set this to 1.
 * It is a compile-time setting, so it cannot be changed at runtime via a
 * packet or memory corruption.
 *
 * DISABLE_FW_UPGRADE set to 0 keeps cross-device firmware upgrade enabled.
 * DISABLE_FW_UPGRADE set to 1 disables it entirely.
 *
 * */

#define DISABLE_FW_UPGRADE 0

/**===================================================== *
 * ===========  Hotkey for output switching  =========== *
 * ===================================================== *
 *
 * Everyone is different, I prefer to use caps lock because I HATE SHOUTING :)
 * You might prefer something else. Pick something from the list found at:
 *
 * https://github.com/hathach/tinyusb/blob/master/src/class/hid/hid.h
 *
 * defined as HID_KEY_<something>
 *
 * In addition, there is an optional modifier you can use for the hotkey
 * switching. Currently, it's set to LEFT CTRL, you can change it by
 * redefining HOTKEY_MODIFIER here from KEYBOARD_MODIFIER_LEFTCTRL to something
 * else (check file referenced below) or HID_KEY_NONE.
 *
 * If you do not want to use a key for switching outputs, you may be tempted
 * to select HID_KEY_NONE here as well; don't do that! That code appears in many
 * HID messages and the result will be a non-functional keyboard. Instead, choose
 * a key that is unlikely to ever appear on a keyboard that you will use.
 * HID_KEY_F24 is probably a good choice as keyboards with 24 function keys
 * are rare.
 *
 * */

#define HOTKEY_MODIFIER  KEYBOARD_MODIFIER_LEFTCTRL
#define HOTKEY_TOGGLE    HID_KEY_CAPS_LOCK

/* --- Output switching: "leader key" sequence (anti-phantom) ------------------
 *
 * Proven hardware-KVM pattern (Aten & co): DOUBLE-TAP a dead key, then a
 * selector. Double-tapping avoids arming on an accidental single press.
 *
 *   Scroll Lock, Scroll Lock, then F1  -> always output A
 *   Scroll Lock, Scroll Lock, then F2  -> always output B
 *   Scroll Lock, Scroll Lock, then F3  -> toggle A<->B
 *
 * The leader taps are withheld from the PC, so NO phantom key is sent. Scroll
 * Lock is the least-used key on a desktop PC keyboard; being a dead key, dropping
 * it when the sequence is abandoned is invisible. A diverging keypress ends the
 * sequence immediately (no added latency), so everyday typing is never delayed.
 *
 * On an Apple keyboard (no Scroll Lock), use e.g. HID_KEY_F13 as the leader.
 */
#define HOTKEY_LEADER_KEY         HID_KEY_SCROLL_LOCK
#define HOTKEY_SELECT_A           HID_KEY_F1
#define HOTKEY_SELECT_B           HID_KEY_F2
#define HOTKEY_SWITCH_TOGGLE      HID_KEY_F3

/* 1 = double-tap the leader to arm (robust, KVM standard); 0 = single tap. */
#define HOTKEY_LEADER_DOUBLE_TAP  1

/* Max gap (ms) between the two leader taps to count as a double-tap. */
#define HOTKEY_LEADER_TAP_WINDOW_MS 400

/* How long (ms) the armed leader waits for a selector key. ~1500 ms is
 * comfortable; raise it for a longer think time. A diverging key cancels early. */
#define HOTKEY_LEADER_TIMEOUT_MS  1500

/**================================================== *
 * ==============  Mouse Speed Factor  ============== *
 * ================================================== *
 *
 * This affects how fast the mouse moves.
 *
 * MOUSE_SPEED_A_FACTOR_X: [1-128], mouse moves at this speed in X direction
 * MOUSE_SPEED_A_FACTOR_Y: [1-128], mouse moves at this speed in Y direction
 *
 * JUMP_THRESHOLD: [0-32768], sets the "force" you need to use to drag the
 * mouse to another screen, 0 meaning no force needed at all, and ~500 some force
 * needed, ~1000 no accidental jumps, you need to really mean it.
 *
 * This is now configurable per-screen.
 *
 * ENABLE_ACCELERATION: [0-1], disables or enables mouse acceleration.
 *
 * */

/* Output A values, default is for the most common ~ 16:9 ratio screen */
#define MOUSE_SPEED_A_FACTOR_X 16
#define MOUSE_SPEED_A_FACTOR_Y 28

/* Output B values, default is for the most common ~ 16:9 ratio screen */
#define MOUSE_SPEED_B_FACTOR_X 16
#define MOUSE_SPEED_B_FACTOR_Y 28

#define JUMP_THRESHOLD 0

/* Mouse acceleration */
#define ENABLE_ACCELERATION 1

/**================================================== *
 * ==============  Screensaver Config  ============== *
 * ================================================== *
 *
 * While this feature is called 'screensaver', it's not actually a
 * screensaver :) Really it's a way to ensure that some sort of mouse
 * activity will be sent to one (or both) outputs when the user has
 * not interacted with that output. This can be used to stop a
 * screensaver or screenlock from activating on the attached computer,
 * or to just watch the mouse pointer bouncing around!
 *
 * When the mode is active on an output, the pointer will jump around
 * the screen like a bouncing-ball in a Pong game (however no click
 * events will be generated, of course).
 *
 * This mode is activated by 'idle time' on a per-output basis; if the
 * mode is enabled for output B, and output B doesn't have any
 * activity for (at least) the specified idle time, then the mode will
 * be activated and will continue until the inactivity time reaches
 * the maximum (if one has been specified). This allows you to stop a
 * screensaver/screenlock from activating while you are still at your
 * desk (but just interacting with the other computer attached to
 * Deskhop), but let it activate if you leave your desk for an
 * extended period of time.
 *
 * Additionally, this mode can be automatically disabled if the output
 * is the currently-active output.
 *
 * If you only set the ENABLED options below, and leave the rest of
 * the defaults in place, then the screensaver mode will activate
 * after 4 minutes (240 seconds) of inactivity, will continue forever,
 * but will only activate on an output that is not currently
 * active.
 *
 * */

/**================================================== *
 *
 * SCREENSAVER_{A|B}_MODE: DISABLED
 *                         PONG
 *                         JITTER
 *
 * */

#define SCREENSAVER_A_MODE DISABLED
#define SCREENSAVER_B_MODE DISABLED

/**================================================== *
 *
 * SCREENSAVER_{A|B}_IDLE_TIME_SEC: Number of seconds that an output
 * must be inactive before the screensaver mode will be activated.
 *
 * */

#define SCREENSAVER_A_IDLE_TIME_SEC 240
#define SCREENSAVER_B_IDLE_TIME_SEC 240

/**================================================== *
 *
 * SCREENSAVER_{A|B}_MAX_TIME_SEC: Number of seconds that the screensaver
 * will run on an output before being deactivated. 0 for indefinitely.
 *
 * */

#define SCREENSAVER_A_MAX_TIME_SEC 0
#define SCREENSAVER_B_MAX_TIME_SEC 0

/**================================================== *
 *
 * SCREENSAVER_{A|B}_ONLY_IF_INACTIVE: [0 or 1] 1 means the
 * screensaver will activate only if the output is inactive.
 *
 * */

#define SCREENSAVER_A_ONLY_IF_INACTIVE 0
#define SCREENSAVER_B_ONLY_IF_INACTIVE 0

/**================================================== *
 * ================  Output OS Config =============== *
 * ================================================== *
 *
 * Defines OS an output connects to. You will need to worry about this only if you have
 * multiple desktops and one of your outputs is MacOS or Windows.
 *
 * Available options: LINUX, MACOS, WINDOWS, OTHER (check main.h for details)
 *
 * OUTPUT_A_OS: OS for output A
 * OUTPUT_B_OS: OS for output B
 *
 * */

#define OUTPUT_A_OS MACOS
#define OUTPUT_B_OS LINUX


/**================================================== *
 * =================  Enforce Ports ================= *
 * ================================================== *
 *
 * If enabled, fixes some device incompatibilities by
 * enforcing keyboard has to be in port A and mouse in port B.
 *
 * ENFORCE_PORTS: [0, 1] - 1 means keyboard has to plug in A and mouse in B
 *                         0 means no such layout is enforced
 *
 * */

#define ENFORCE_PORTS 0


/**================================================== *
 * =============  Enforce Boot Protocol ============= *
 * ================================================== *
 *
 * If enabled, fixes some device incompatibilities by
 * enforcing the boot protocol (which is simpler to parse
 * and with less variation)
 *
 * ENFORCE_KEYBOARD_BOOT_PROTOCOL: [0, 1] - 1 means keyboard will forcefully use
 *                                          the boot protocol
 *                                        - 0 means no such thing is enforced
 *
 * */

#define ENFORCE_KEYBOARD_BOOT_PROTOCOL 0


/**================================================== *
 * ============  Clone USB Identity ================= *
 * ================================================== *
 *
 * If enabled, the switch dynamically replicates the connected
 * keyboard's USB identity (VID, PID, bcdDevice, manufacturer,
 * product and serial strings) on BOTH outputs, so both computers
 * see the same device identity as the real keyboard.
 *
 * The board the keyboard is plugged into captures the identity and
 * shares it with the other board over UART; the captured value is
 * stored in flash so it stays stable across reboots.
 *
 * Note: a USB port can only carry one VID/PID, so the mouse keeps
 * working but its own identity is not replicated. Config mode always
 * keeps the stock DeskHop identity.
 *
 * CLONE_USB_IDENTITY: [0, 1] - 1 clone the keyboard identity onto the outputs
 *                            - 0 keep the (compile-time) static identity
 *
 * */

#define CLONE_USB_IDENTITY 1


/**================================================== *
 * ===========  Switch On Hotkey Only =============== *
 * ================================================== *
 *
 * By default DeskHop switches outputs both via the hotkey AND
 * by dragging the mouse across the screen border (the two screens
 * behave like one continuous desktop).
 *
 * If you run two independent computers, each with its own single
 * screen, and only want to switch with the keyboard shortcut, enable
 * this. The mouse then never switches outputs on its own; the active
 * computer keeps receiving input until you press the hotkey again.
 *
 * SWITCH_HOTKEY_ONLY: [0, 1] - 1 switch only via the hotkey (no border switch)
 *                            - 0 stock behaviour (hotkey + mouse border)
 *
 * */

#define SWITCH_HOTKEY_ONLY 1

/**================================================== *
 * ==========  Mouse chord output switching  ========== *
 * ================================================== *
 *
 * Press left+right together, TWICE in a row, to toggle the output (like the
 * keyboard leader's double tap: a lone chord does nothing). The chord is
 * swallowed: neither computer ever sees those clicks. Modelled on libinput's
 * middle-button emulation (chord.c):
 *
 * MOUSE_CHORD_SWITCH:     [0, 1] - 1 enabled (off in gaming mode)
 * MOUSE_CHORD_WINDOW_MS:  max gap between the two presses of a chord. A lone
 *                         left/right press is withheld at most this long (a
 *                         plain click is only shifted to its release). 100 ms
 *                         covers the measured human chords (0..81 ms; libinput
 *                         uses 50, too short for some users). Measured again (2026-12-03, 31
 *                         chords): 0..61 ms; plain clicks 60..290 ms long,
 *                         never overlapping the other button.
 * MOUSE_CHORD_DOUBLE_MS:  max gap between the end of the first chord and the
 *                         start of the second. Measured on the kiosk
 *                         (2026-12-03): doubles 90..530 ms, lone chords
 *                         >= 1.1 s apart -> 700 ms.
 * */

#define MOUSE_CHORD_SWITCH     1
#define MOUSE_CHORD_WINDOW_MS  100
#define MOUSE_CHORD_DOUBLE_MS  700
/* Pointer movement (mouse counts, |dx|+|dy|) while a press is withheld that
   flushes it at once, before the movement: a fast drag starts where the button
   went down. Chords are made with a still mouse; a few counts absorb jitter. */
#define MOUSE_CHORD_MOVE_FLUSH 4

/**================================================== *
 * ============  "Dark room" onboard LEDs  ========== *
 * ================================================== *
 *
 * LED_DARK_AFTER_S: after this many seconds without a human touching the
 * keyboard or the mouse (on either board), the onboard LEDs of both boards stay
 * off, so they don't light up the room. Not a sleep mode: switching, injection
 * from the COM port and everything else keep working. The next real keypress
 * or mouse movement lights them again at once (the board that has the device
 * tells the other one over the UART). COM injection does not count as a human.
 * 0 disables it.
 * */

#define LED_DARK_AFTER_S 1800


/**================================================== *
 * ===============  Key Routing Rules  ============== *
 * ================================================== *
 *
 * Keys that always go to a given PC, whatever the active output (by default
 * the numeric keypad and Right Ctrl always reach PC A): key_routing.conf at
 * the root of the repository, read at build time (see KEY_ROUTING.md). The
 * routing is strict: always applied, no runtime on/off, and COM injection
 * refuses keys reserved to the other PC. Another file can
 * be given with cmake -DDH_KEY_ROUTING=<path>.
 *
 * */
