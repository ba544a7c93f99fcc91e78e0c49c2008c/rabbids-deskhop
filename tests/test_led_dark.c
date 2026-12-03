/*
 * Host-compiled tests for the "dark room" LED latch (src/led_dark.c).
 * Build & run with: make   (see tests/Makefile)
 */
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>

#include "led_dark.h"

static int g_checks = 0, g_failures = 0;
#define CHECK(cond, msg) do { g_checks++; if (!(cond)) { g_failures++; \
    printf("  FAIL [%s:%d] %s\n", __FILE__, __LINE__, (msg)); } } while (0)

#define MIN(x) ((uint32_t)(x) * 60000u)

int main(void) {
    printf("led dark latch:\n");
    led_dark_t d = {0};
    uint32_t T = MIN(30), last = 0;

    CHECK(!led_dark_step(&d, 1000, last, T), "lit at boot");
    CHECK(!led_dark_step(&d, T, last, T), "still lit at exactly the timeout");
    CHECK(led_dark_step(&d, T + 1, last, T), "dark just after the timeout");
    CHECK(led_dark_step(&d, MIN(600), last, T), "stays dark (hours later)");
    last = MIN(600) + 5;
    CHECK(!led_dark_step(&d, last, last, T), "input lights it again at once");
    CHECK(!led_dark_step(&d, last + MIN(29), last, T), "lit for the next 30 min");
    CHECK(led_dark_step(&d, last + MIN(31), last, T), "then dark again");

    /* 32-bit ms counter wrap (~49.7 days of no input): stays dark */
    led_dark_t w = {0};
    uint32_t l2 = 0xFFFFFFF0u - MIN(40);
    CHECK(led_dark_step(&w, l2 + MIN(31), l2, T), "dark before the wrap");
    CHECK(led_dark_step(&w, l2 + 0x80000000u, l2, T), "still dark half a wrap later");
    CHECK(led_dark_step(&w, l2 + 5, l2, T), "elapsed wrapped to ~0: still dark (no new input)");
    CHECK(!led_dark_step(&w, l2 + 10, l2 + 7, T), "new input across the wrap: lit");
    /* input timestamps that wrap the counter */
    led_dark_t x = {0};
    uint32_t l3 = 0xFFFFFFFFu - 100;
    CHECK(!led_dark_step(&x, l3 + 200, l3, T), "now wrapped past 0, 200 ms later: lit");
    CHECK(led_dark_step(&x, l3 + MIN(31), l3, T), "dark 31 min later across the wrap");

    /* disabled */
    led_dark_t z = {.dark = true, .ref_ms = 3};
    CHECK(!led_dark_step(&z, MIN(999), 0, 0), "timeout 0: never dark (and clears)");

    printf("  %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
