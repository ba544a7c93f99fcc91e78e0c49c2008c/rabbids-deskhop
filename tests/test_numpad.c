/*
 * Host-compiled regression tests for the numeric keypad pinned to output A
 * (src/numpad.c / src/include/numpad.h).
 *
 * Build & run with: make   (see tests/Makefile)
 */

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "numpad.h"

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

/* HID usage IDs used below (Keyboard/Keypad page). */
#define K_A          0x04
#define K_C          0x06
#define K_1          0x1E
#define K_ENTER      0x28
#define K_NONUS_BS   0x64 /* ISO key next to Left Shift (« < > » on the CA-FR Lenovo) */
#define KP_NUM_LOCK  0x53
#define KP_DIVIDE    0x54
#define KP_MULTIPLY  0x55
#define KP_MINUS     0x56
#define KP_PLUS      0x57
#define KP_ENTER     0x58
#define KP_1         0x59
#define KP_7         0x5F
#define KP_0         0x62
#define KP_PERIOD    0x63
#define KP_EQUAL     0x67
#define KP_COMMA     0x85
#define MOD_LCTRL    0x01
#define MOD_LSHIFT   0x02
#define MOD_LGUI     0x08
#define MOD_RCTRL    0x10
#define MOD_RALT     0x40 /* AltGr on the CA-FR layout */

static numpad_report_t rpt(uint8_t modifier, uint8_t k0, uint8_t k1, uint8_t k2) {
    numpad_report_t r;
    memset(&r, 0, sizeof r);
    r.modifier   = modifier;
    r.keycode[0] = k0;
    r.keycode[1] = k1;
    r.keycode[2] = k2;
    return r;
}

static bool same(const numpad_report_t *a, const numpad_report_t *b) {
    return memcmp(a, b, sizeof *a) == 0;
}

static void test_keypad_membership(void) {
    printf("keypad membership\n");
    /* The 17 keys of the keypad on the photo: Num Lock .. decimal point. */
    for (int key = KP_NUM_LOCK; key <= KP_PERIOD; key++)
        CHECK(numpad_is_key((uint8_t)key), "0x53..0x63 are keypad keys");
    CHECK(numpad_is_key(KP_ENTER), "keypad Enter is pinned");
    CHECK(numpad_is_key(KP_EQUAL) && numpad_is_key(KP_COMMA), "keypad = and , are pinned");

    CHECK(!numpad_is_key(0), "empty slot is not a key");
    CHECK(!numpad_is_key(K_NONUS_BS), "0x64 (ISO < > key) is NOT the keypad");
    CHECK(!numpad_is_key(K_ENTER), "main Enter is not the keypad");
    CHECK(!numpad_is_key(K_1), "top-row 1 is not the keypad");
    CHECK(!numpad_is_key(0x52), "Up arrow (0x52) is not the keypad");
}

static void test_plain_typing_untouched(void) {
    printf("plain typing\n");
    numpad_report_t in = rpt(MOD_LSHIFT, K_A, K_C, 0), pinned, rest;
    numpad_split(&in, &pinned, &rest);

    numpad_report_t empty = rpt(0, 0, 0, 0);
    CHECK(same(&pinned, &empty), "no keypad key: pinned is empty, modifier included");
    CHECK(same(&rest, &in), "no keypad key: rest is the whole report");
}

static void test_lone_modifier_stays_off_a(void) {
    printf("lone modifier\n");
    numpad_report_t in = rpt(MOD_LCTRL | MOD_LGUI, 0, 0, 0), pinned, rest;
    numpad_split(&in, &pinned, &rest);

    CHECK(pinned.modifier == 0, "Ctrl/GUI alone never reach A");
    CHECK(rest.modifier == (MOD_LCTRL | MOD_LGUI), "Ctrl/GUI alone go to the active output");

    in = rpt(MOD_RCTRL, 0, 0, 0);
    numpad_split(&in, &pinned, &rest);
    CHECK(pinned.modifier == MOD_RCTRL && rest.modifier == 0, "Right Ctrl alone goes to A only");

    in = rpt(MOD_RCTRL | MOD_RALT | MOD_LSHIFT, K_A, 0, 0);
    numpad_split(&in, &pinned, &rest);
    numpad_report_t want_p = rpt(MOD_RCTRL, 0, 0, 0), want_r = rpt(MOD_RALT | MOD_LSHIFT, K_A, 0, 0);
    CHECK(same(&pinned, &want_p), "Right Ctrl + letter: Right Ctrl still to A");
    CHECK(same(&rest, &want_r), "letter, AltGr and Shift stay on B");
}

static void test_modifier_with_keypad(void) {
    printf("modifier + keypad\n");
    numpad_report_t in = rpt(MOD_RCTRL, KP_1, 0, 0), pinned, rest;
    numpad_split(&in, &pinned, &rest);

    numpad_report_t want_pinned = rpt(MOD_RCTRL, KP_1, 0, 0);
    numpad_report_t empty       = rpt(0, 0, 0, 0);
    CHECK(same(&pinned, &want_pinned), "Right Ctrl + keypad 1 reaches A as a shortcut");
    CHECK(same(&rest, &empty), "B sees nothing of it");

    in = rpt(MOD_LCTRL | MOD_LSHIFT, KP_1, 0, 0);
    numpad_split(&in, &pinned, &rest);
    numpad_report_t want_p2 = rpt(0, KP_1, 0, 0), want_r2 = rpt(MOD_LCTRL | MOD_LSHIFT, 0, 0, 0);
    CHECK(same(&pinned, &want_p2), "left modifiers never reach A, even with the keypad");
    CHECK(same(&rest, &want_r2), "left modifiers stay held on B");
}

static void test_mixed_report(void) {
    printf("mixed report\n");
    numpad_report_t in, pinned, rest;
    memset(&in, 0, sizeof in);
    uint8_t keys[NUMPAD_KEYS] = {K_A, KP_7, K_NONUS_BS, KP_ENTER, K_C, KP_PERIOD};
    memcpy(in.keycode, keys, sizeof keys);
    in.modifier = MOD_LSHIFT;
    numpad_split(&in, &pinned, &rest);

    uint8_t want_p[NUMPAD_KEYS] = {KP_7, KP_ENTER, KP_PERIOD, 0, 0, 0};
    uint8_t want_r[NUMPAD_KEYS] = {K_A, K_NONUS_BS, K_C, 0, 0, 0};
    CHECK(memcmp(pinned.keycode, want_p, sizeof want_p) == 0, "keypad keys packed, in order");
    CHECK(memcmp(rest.keycode, want_r, sizeof want_r) == 0, "other keys packed, in order");
    CHECK(pinned.modifier == 0 && rest.modifier == MOD_LSHIFT, "Shift stays on B");
}

static void test_gaps_and_full_keypad(void) {
    printf("gaps / all keypad\n");
    numpad_report_t in, pinned, rest;
    memset(&in, 0, sizeof in);
    uint8_t keys[NUMPAD_KEYS] = {0, KP_DIVIDE, 0, KP_MULTIPLY, KP_MINUS, KP_PLUS};
    memcpy(in.keycode, keys, sizeof keys);
    numpad_split(&in, &pinned, &rest);

    uint8_t want_p[NUMPAD_KEYS] = {KP_DIVIDE, KP_MULTIPLY, KP_MINUS, KP_PLUS, 0, 0};
    CHECK(memcmp(pinned.keycode, want_p, sizeof want_p) == 0, "zero slots skipped");
    numpad_report_t empty = rpt(0, 0, 0, 0);
    CHECK(same(&rest, &empty), "nothing left for the active output");
}

static void test_in_place_aliasing(void) {
    printf("aliasing\n");
    numpad_report_t r = rpt(MOD_LCTRL | MOD_RCTRL, K_A, KP_0, KP_NUM_LOCK), rest;
    numpad_split(&r, &r, &rest);
    numpad_report_t want_pinned = rpt(MOD_RCTRL, KP_0, KP_NUM_LOCK, 0);
    numpad_report_t want_rest   = rpt(MOD_LCTRL, K_A, 0, 0);
    CHECK(same(&r, &want_pinned), "in == pinned works");
    CHECK(same(&rest, &want_rest), "rest correct when in == pinned");

    numpad_report_t pinned;
    r = rpt(0, KP_1, K_A, 0);
    numpad_split(&r, &pinned, &r);
    numpad_report_t want_p2 = rpt(0, KP_1, 0, 0), want_r2 = rpt(0, K_A, 0, 0);
    CHECK(same(&pinned, &want_p2) && same(&r, &want_r2), "in == rest works");
}

/* Feeds a sequence of reports through numpad_route, as send_key does while B
   is active, and records what reaches A. */
typedef struct {
    numpad_route_t route;
    bool down_on_a;           /* mirror of route.down_on_a, for the checks */
    int sent_to_a;            /* reports sent to A so far */
    int sent_to_b;            /* reports sent to B so far */
    numpad_report_t last_a;   /* last report A received */
    numpad_report_t last_b;   /* last report B received */
} route_sim_t;

static void step(route_sim_t *sim, numpad_report_t in) {
    numpad_report_t pinned, rest;
    bool send_a, send_b;
    sim->route.down_on_a = sim->down_on_a; /* lets a test simulate a reset */
    numpad_route(&in, &sim->route, &pinned, &rest, &send_a, &send_b);
    sim->down_on_a = sim->route.down_on_a;
    if (send_a) {
        sim->sent_to_a++;
        sim->last_a = pinned;
    }
    if (send_b) {
        sim->sent_to_b++;
        sim->last_b = rest;
    }
}

static void test_route_press_release(void) {
    printf("route: keypad press / release\n");
    route_sim_t sim = {0};
    numpad_report_t empty = rpt(0, 0, 0, 0), kp1 = rpt(0, KP_1, 0, 0);

    step(&sim, kp1);
    CHECK(sim.sent_to_a == 1 && same(&sim.last_a, &kp1), "KP1 down reaches A");
    CHECK(same(&sim.last_b, &empty), "B gets nothing held");
    step(&sim, empty);
    CHECK(sim.sent_to_a == 2 && same(&sim.last_a, &empty), "KP1 up: A gets the release");
    CHECK(!sim.down_on_a, "nothing held on A afterwards");
    step(&sim, empty);
    CHECK(sim.sent_to_a == 2, "no extra report once released");
}

static void test_route_typing_on_b(void) {
    printf("route: typing on B\n");
    route_sim_t sim = {0};
    step(&sim, rpt(0, K_A, 0, 0));
    step(&sim, rpt(MOD_LSHIFT, K_A, K_C, 0));
    step(&sim, rpt(MOD_LCTRL | MOD_LGUI | MOD_RALT, 0, 0, 0));
    step(&sim, rpt(MOD_LCTRL, KP_1, 0, 0));
    CHECK(sim.sent_to_a == 1 && sim.last_a.modifier == 0, "left Ctrl + keypad: only the key reaches A");
    step(&sim, rpt(0, 0, 0, 0));
    CHECK(sim.sent_to_a == 2, "released on A");
    step(&sim, rpt(MOD_LSHIFT, K_C, 0, 0));
    step(&sim, rpt(0, 0, 0, 0));
    CHECK(sim.sent_to_a == 2, "letters and left/AltGr modifiers never reach A");
}

static void test_route_modifier_held_after_keypad(void) {
    printf("route: Right Ctrl held across a keypad key\n");
    route_sim_t sim = {0};
    numpad_report_t empty = rpt(0, 0, 0, 0), rctrl = rpt(MOD_RCTRL, 0, 0, 0);
    numpad_report_t rctrl_kp1 = rpt(MOD_RCTRL, KP_1, 0, 0);

    step(&sim, rctrl);
    CHECK(sim.sent_to_a == 1 && same(&sim.last_a, &rctrl), "Right Ctrl down reaches A");
    CHECK(same(&sim.last_b, &empty), "B never sees Right Ctrl");
    step(&sim, rctrl_kp1);
    CHECK(sim.sent_to_a == 2 && same(&sim.last_a, &rctrl_kp1), "Right Ctrl + KP1 reaches A");
    step(&sim, rctrl);
    CHECK(sim.sent_to_a == 3 && same(&sim.last_a, &rctrl), "KP1 up, Right Ctrl still held on A");
    step(&sim, empty);
    CHECK(sim.sent_to_a == 4 && same(&sim.last_a, &empty) && !sim.down_on_a, "Right Ctrl up: released on A");
    step(&sim, empty);
    CHECK(sim.sent_to_a == 4, "nothing more to A");
}

static void test_route_mixed_keys(void) {
    printf("route: keypad and letter together\n");
    route_sim_t sim = {0};
    numpad_report_t kp7 = rpt(0, KP_7, 0, 0), a = rpt(0, K_A, 0, 0);

    step(&sim, rpt(0, KP_7, K_A, 0));
    CHECK(same(&sim.last_a, &kp7) && same(&sim.last_b, &a), "each key reaches its own PC");
    step(&sim, rpt(0, KP_7, 0, 0));
    CHECK(sim.sent_to_a == 2 && same(&sim.last_a, &kp7), "KP7 still held on A");
    step(&sim, rpt(0, 0, 0, 0));
    CHECK(sim.sent_to_a == 3 && !sim.down_on_a, "released on A");
}

static void test_route_reset_after_switch(void) {
    printf("route: output switch resets the tracking\n");
    route_sim_t sim = {0};
    numpad_report_t kp7 = rpt(0, KP_7, 0, 0);

    step(&sim, kp7);
    /* release_all_keys() on an output switch: A got an empty report elsewhere. */
    sim.down_on_a = false;
    step(&sim, kp7);
    CHECK(sim.sent_to_a == 2 && same(&sim.last_a, &kp7), "a still-held key is pressed again on A");
}

static void test_route_b_only_on_change(void) {
    printf("route: B only gets changes\n");
    route_sim_t sim = {0};
    numpad_report_t empty = rpt(0, 0, 0, 0), shift = rpt(MOD_LSHIFT, 0, 0, 0);

    step(&sim, empty);
    CHECK(sim.sent_to_b == 1 && same(&sim.last_b, &empty), "first report always reaches B");
    step(&sim, rpt(0, KP_1, 0, 0));
    step(&sim, empty);
    step(&sim, rpt(MOD_RCTRL, KP_7, 0, 0));
    step(&sim, empty);
    CHECK(sim.sent_to_b == 1, "keypad / Right Ctrl events never overwrite B's state");
    step(&sim, shift);
    CHECK(sim.sent_to_b == 2 && same(&sim.last_b, &shift), "a change for B still goes out");
    step(&sim, rpt(MOD_LSHIFT, KP_1, 0, 0));
    CHECK(sim.sent_to_b == 2, "keypad while Shift held: B not re-sent");

    numpad_route_reset(&sim.route);
    sim.down_on_a = false;
    step(&sim, shift);
    CHECK(sim.sent_to_b == 3, "after a reset (output switch) B gets the state again");
}

int main(void) {
    test_keypad_membership();
    test_plain_typing_untouched();
    test_lone_modifier_stays_off_a();
    test_modifier_with_keypad();
    test_mixed_report();
    test_gaps_and_full_keypad();
    test_in_place_aliasing();
    test_route_press_release();
    test_route_typing_on_b();
    test_route_modifier_held_after_keypad();
    test_route_mixed_keys();
    test_route_reset_after_switch();
    test_route_b_only_on_change();

    printf("\nnumpad: %d/%d checks passed\n", g_checks - g_failures, g_checks);
    if (g_failures) {
        printf("numpad: %d FAILURE(S)\n", g_failures);
        return 1;
    }
    return 0;
}
