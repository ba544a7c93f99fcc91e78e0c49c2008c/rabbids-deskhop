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
}

static void test_modifier_with_keypad(void) {
    printf("modifier + keypad\n");
    numpad_report_t in = rpt(MOD_LCTRL, KP_1, 0, 0), pinned, rest;
    numpad_split(&in, &pinned, &rest);

    numpad_report_t want_pinned = rpt(MOD_LCTRL, KP_1, 0, 0);
    numpad_report_t want_rest   = rpt(MOD_LCTRL, 0, 0, 0);
    CHECK(same(&pinned, &want_pinned), "Ctrl + keypad 1 reaches A as a shortcut");
    CHECK(same(&rest, &want_rest), "the held Ctrl stays on the active output");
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
    CHECK(pinned.modifier == MOD_LSHIFT && rest.modifier == MOD_LSHIFT, "Shift on both sides");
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
    numpad_report_t r = rpt(MOD_LCTRL, K_A, KP_0, KP_NUM_LOCK), rest;
    numpad_split(&r, &r, &rest);
    numpad_report_t want_pinned = rpt(MOD_LCTRL, KP_0, KP_NUM_LOCK, 0);
    numpad_report_t want_rest   = rpt(MOD_LCTRL, K_A, 0, 0);
    CHECK(same(&r, &want_pinned), "in == pinned works");
    CHECK(same(&rest, &want_rest), "rest correct when in == pinned");

    numpad_report_t pinned;
    r = rpt(0, KP_1, K_A, 0);
    numpad_split(&r, &pinned, &r);
    numpad_report_t want_p2 = rpt(0, KP_1, 0, 0), want_r2 = rpt(0, K_A, 0, 0);
    CHECK(same(&pinned, &want_p2) && same(&r, &want_r2), "in == rest works");
}

int main(void) {
    test_keypad_membership();
    test_plain_typing_untouched();
    test_lone_modifier_stays_off_a();
    test_modifier_with_keypad();
    test_mixed_report();
    test_gaps_and_full_keypad();
    test_in_place_aliasing();

    printf("\nnumpad: %d/%d checks passed\n", g_checks - g_failures, g_checks);
    if (g_failures) {
        printf("numpad: %d FAILURE(S)\n", g_failures);
        return 1;
    }
    return 0;
}
