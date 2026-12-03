/*
 * Host-compiled regression tests for the pure mouse-chord state machine
 * (src/chord.c / src/include/chord.h): double left+right chord = switch output.
 *
 * Build & run with: make   (see tests/Makefile)
 */

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "chord.h"

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond, msg)                                                      \
    do {                                                                      \
        g_checks++;                                                           \
        if (!(cond)) {                                                        \
            g_failures++;                                                     \
            printf("  FAIL [%s:%d] %s\n", __FILE__, __LINE__, (msg));         \
        }                                                                     \
    } while (0)

#define L CHORD_BTN_LEFT
#define R CHORD_BTN_RIGHT
#define M 0x04
#define MS(x) ((uint64_t)(x) * 1000u)

static const chord_cfg_t CFG = {.enabled = true, .chord_window_ms = 100, .double_window_ms = 500, .move_flush = 4};

static chord_state_t S;
static chord_out_t O;
static uint64_t T;

static void reset(void) { memset(&S, 0, sizeof S); memset(&O, 0, sizeof O); T = MS(1000); }
static chord_result_t at(uint64_t ms, uint8_t b) { T += MS(ms); return chord_process(&S, &CFG, b, 0, 0, T, &O); }
static chord_result_t mv(uint64_t ms, uint8_t b, int dx, int dy) { T += MS(ms); return chord_process(&S, &CFG, b, dx, dy, T, &O); }

/* A plain click: shifted to its release, never lost or lengthened. */
static void test_plain_click(void) {
    reset();
    CHECK(at(0, L) == CHORD_PASS && O.out == 0, "left press withheld");
    CHECK(at(60, 0) == CHORD_PASS && O.has_pre && O.pre == L && O.out == 0, "released: press then release replayed");
    CHECK(at(10, R) == CHORD_PASS && O.out == 0, "right press withheld");
    CHECK(at(80, 0) == CHORD_PASS && O.has_pre && O.pre == R && O.out == 0, "right click replayed");
}

/* Held past the window: released by the tick, then a normal hold / drag. */
static void test_hold_and_drag(void) {
    reset();
    at(0, L);
    CHECK(!chord_tick(&S, &CFG, T + MS(50), &O), "no flush inside the window");
    CHECK(chord_tick(&S, &CFG, T + MS(101), &O) && O.out == L, "flushed after the window");
    T += MS(101);
    CHECK(at(5, L) == CHORD_PASS && O.out == L, "still held: forwarded");
    CHECK(at(200, L | R) == CHORD_PASS && O.out == (L | R), "right during a drag: passes (no chord)");
    CHECK(at(50, 0) == CHORD_PASS && O.out == 0, "released");
    /* late second button (after the window, without a tick) = plain press */
    reset();
    at(0, R);
    CHECK(at(150, R | L) == CHORD_PASS && O.out == (R | L), "too late: both forwarded");
}

/* Middle (or any other) button: never delayed, never part of a chord. */
static void test_other_buttons(void) {
    reset();
    CHECK(at(0, M) == CHORD_PASS && O.out == M, "middle not delayed");
    CHECK(at(20, M | L) == CHORD_PASS && O.out == (M | L), "left while middle held: not withheld");
    CHECK(at(20, 0) == CHORD_PASS && O.out == 0, "released");
    reset();
    at(0, L);
    CHECK(at(20, L | M) == CHORD_PASS && O.out == (L | M), "middle joins a pending left: left released at once");
}

/* One chord: swallowed, no switch (no false positive). */
static void test_single_chord(void) {
    reset();
    CHECK(at(0, L) == CHORD_PASS && O.out == 0, "1st button withheld");
    CHECK(at(40, L | R) == CHORD_PASS && O.out == 0, "chord: nothing forwarded");
    CHECK(at(100, R) == CHORD_PASS && O.out == 0, "one released: still swallowed");
    CHECK(at(30, 0) == CHORD_PASS && O.out == 0, "both released: no switch");
    CHECK(at(2000, L) == CHORD_PASS && O.out == 0, "later click: withheld again (new pending)");
    CHECK(at(50, 0) == CHORD_PASS && O.has_pre && O.pre == L && O.out == 0, "and replayed");
}

/* Two chords in a row: switch on the second release. */
static void test_double_chord(void) {
    reset();
    at(0, L); at(30, L | R); at(120, 0);           /* chord 1 */
    CHECK(at(200, R) == CHORD_PASS && O.out == 0, "chord 2 starts");
    CHECK(at(20, L | R) == CHORD_PASS && O.out == 0, "chord 2 held: swallowed");
    CHECK(at(100, 0) == CHORD_SWITCH && O.out == 0, "chord 2 released: switch");
    CHECK(at(300, L) == CHORD_PASS && O.out == 0, "after the switch: a third chord would start over");
    CHECK(at(20, L | R) == CHORD_PASS, "chord 3 held");
    CHECK(at(80, 0) == CHORD_PASS, "chord 3 alone: no switch");
    /* both buttons in one report count as a chord too */
    reset();
    at(0, L | R); at(100, 0);
    at(150, L | R);
    CHECK(at(100, 0) == CHORD_SWITCH, "simultaneous reports: switch");
}

/* The second chord must come soon, and a click in between cancels. */
static void test_double_window(void) {
    reset();
    at(0, L); at(30, L | R); at(100, 0);
    at(600, L); at(30, L | R);
    CHECK(at(100, 0) == CHORD_PASS, "second chord too late: no switch");
    CHECK(at(100, L) == CHORD_PASS, "but it armed: a quick third one…");
    at(30, L | R);
    CHECK(at(100, 0) == CHORD_SWITCH, "…switches");
    reset();
    at(0, L); at(30, L | R); at(100, 0);
    at(100, L); at(60, 0);                         /* plain click in between */
    at(100, R); at(30, R | L);
    CHECK(at(100, 0) == CHORD_PASS, "click between the chords: no switch");
}

/* The measured chords of the user (gap 0..81 ms) are all recognised. */
static void test_measured_gaps(void) {
    const unsigned gaps[] = {0, 9, 10, 20, 50, 80, 81};
    for (unsigned i = 0; i < sizeof gaps / sizeof gaps[0]; i++) {
        reset();
        at(0, L);
        at(gaps[i], L | R);
        CHECK(S.state == CHORD_HELD, "measured gap recognised as a chord");
        CHECK(O.out == 0, "and swallowed");
    }
}

/* A fast drag: the withheld press goes out BEFORE the movement. */
static void test_drag_flush(void) {
    reset();
    at(0, L);
    CHECK(mv(5, L, 1, -1) == CHORD_PASS && !O.has_pre && O.out == 0, "jitter (2 counts): still withheld");
    CHECK(mv(5, L, 3, 0) == CHORD_PASS && O.has_pre && O.pre == L && O.out == L, "moves: press first, then the movement with it");
    CHECK(S.state == CHORD_IDLE, "plain drag from now on");
    CHECK(mv(5, L | R, 10, 0) == CHORD_PASS && O.out == (L | R), "right during the drag: passes");
    /* jitter during a chord does not break it */
    reset();
    at(0, R);
    mv(20, R, 1, 1);
    CHECK(mv(20, R | L, 1, 0) == CHORD_PASS && S.state == CHORD_HELD && O.out == 0, "chord with jitter recognised");
}

static void test_disabled(void) {
    const chord_cfg_t off = {.enabled = false, .chord_window_ms = 100, .double_window_ms = 500};
    reset();
    chord_process(&S, &off, L, 0, 0, T, &O);
    CHECK(O.out == L, "disabled: pass-through");
    CHECK(!chord_tick(&S, &off, T + MS(500), &O), "disabled: no tick");
}

int main(void) {
    printf("chord state machine:\n");
    test_plain_click();
    test_hold_and_drag();
    test_other_buttons();
    test_single_chord();
    test_double_chord();
    test_double_window();
    test_measured_gaps();
    test_drag_flush();
    test_disabled();
    printf("  %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
