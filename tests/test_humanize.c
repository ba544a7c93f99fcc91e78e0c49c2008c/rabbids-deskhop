/* Host tests for humanize.c (STORY-52): distributions stay in their bounds and
 * mouse paths always sum exactly to the requested move. */

#include "humanize.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static int failures;

#define CHECK(cond, ...)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            failures++;                                     \
            fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); \
            fprintf(stderr, __VA_ARGS__);                   \
            fputc('\n', stderr);                            \
        }                                                   \
    } while (0)

static int cmp_u32(const void *a, const void *b) {
    uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
    return x < y ? -1 : x > y;
}

static uint32_t median(uint32_t *v, int n) {
    qsort(v, n, sizeof(*v), cmp_u32);
    return v[n / 2];
}

#define N 5000

static void test_key_timings(void) {
    hz_rng_t r;
    hz_seed(&r, 12345);
    static uint32_t v[N];

    for (int i = 0; i < N; i++) {
        v[i] = hz_key_hold_ms(&r);
        CHECK(v[i] >= 40 && v[i] <= 220, "hold %u out of 40..220", v[i]);
    }
    uint32_t m = median(v, N);
    CHECK(m >= 88 && m <= 102, "hold median %u not ~95", m);

    /* alternate hands (f -> j) faster than same finger (f -> r... use f -> v) */
    for (int i = 0; i < N; i++) {
        v[i] = hz_interkey_ms(&r, 0x09 /* f */, 0x0D /* j */, 'f');
        CHECK(v[i] >= 30 && v[i] <= 2500, "interkey %u out of bounds", v[i]);
    }
    uint32_t alt = median(v, N);
    for (int i = 0; i < N; i++)
        v[i] = hz_interkey_ms(&r, 0x09 /* f */, 0x05 /* b, same finger */, 'f');
    uint32_t same = median(v, N);
    CHECK(alt >= 100 && alt <= 140, "alternate-hand median %u not ~120", alt);
    CHECK(same > alt + 60, "same finger (%u) should be much slower than alternate (%u)", same, alt);

    /* pause after a space and after punctuation */
    for (int i = 0; i < N; i++)
        v[i] = hz_interkey_ms(&r, 0x2C, 0x09, ' ');
    uint32_t after_space = median(v, N);
    for (int i = 0; i < N; i++)
        v[i] = hz_interkey_ms(&r, 0x37, 0x2C, '.');
    uint32_t after_dot = median(v, N);
    CHECK(after_space > 200, "after space median %u too short", after_space);
    CHECK(after_dot > 300, "after punctuation median %u too short", after_dot);

    for (int i = 0; i < N; i++) {
        uint32_t g = hz_action_gap_ms(&r, false), s = hz_action_gap_ms(&r, true);
        CHECK(g >= 40 && g <= 160, "gap %u", g);
        CHECK(s >= 150 && s <= 450, "switch gap %u", s);
        uint32_t l = hz_mod_lead_ms(&r), g2 = hz_mod_lag_ms(&r);
        CHECK(l >= 30 && l <= 90 && g2 >= 20 && g2 <= 70, "mod lead/lag %u/%u", l, g2);
    }
}

static void test_clicks(void) {
    hz_rng_t r;
    hz_seed(&r, 7);
    static uint32_t v[N];
    for (int i = 0; i < N; i++) {
        v[i] = hz_click_hold_ms(&r, HZ_BTN_LEFT);
        CHECK(v[i] >= 48 && v[i] <= 300, "click hold %u", v[i]);
    }
    uint32_t left = median(v, N);
    for (int i = 0; i < N; i++)
        v[i] = hz_click_hold_ms(&r, HZ_BTN_RIGHT);
    uint32_t right = median(v, N);
    CHECK(left >= 78 && left <= 92, "left median %u not ~85", left);
    CHECK(right >= 97 && right <= 113, "right median %u not ~105", right);
}

/* Run a planned path; returns the number of ticks, sets duration and checks
   the sum. */
static int run_path(int32_t dx, int32_t dy, uint32_t seed, uint32_t *dur, int *max_step) {
    hz_rng_t r;
    hz_seed(&r, seed);
    hz_path_t p;
    hz_path_plan(&p, &r, dx, dy);
    int32_t sx = 0, sy = 0;
    int ticks = 0;
    *dur      = 0;
    *max_step = 0;
    int16_t ox, oy;
    uint32_t w;
    while (hz_path_next(&p, &ox, &oy, &w)) {
        sx += ox;
        sy += oy;
        *dur += w;
        int st = abs(ox) > abs(oy) ? abs(ox) : abs(oy);
        if (st > *max_step)
            *max_step = st;
        CHECK(++ticks < 100000, "path does not end");
        if (ticks >= 100000)
            break;
    }
    CHECK(sx == dx && sy == dy, "path (%d,%d) seed %u summed to (%d,%d)", dx, dy, seed, sx, sy);
    return ticks;
}

static void test_paths(void) {
    static const int32_t moves[][2] = {
        {0, 0}, {1, 0}, {0, -1}, {3, 4}, {20, 0}, {200, 0}, {0, 200}, {-200, 0},
        {150, -90}, {500, 300}, {-1200, 700}, {32767, 0}, {-32767, -32767}, {7, -13},
    };
    for (size_t i = 0; i < sizeof(moves) / sizeof(moves[0]); i++)
        for (uint32_t seed = 1; seed <= 300; seed++) {
            uint32_t dur;
            int mx;
            run_path(moves[i][0], moves[i][1], seed, &dur, &mx);
        }

    /* a 500 px move takes a human time (Fitts ~ 0.75 s + correction) and is
       made of many small reports, not one jump */
    uint32_t dur;
    int mx;
    int ticks = run_path(500, 0, 42, &dur, &mx);
    CHECK(dur >= 500 && dur <= 1600, "500 px move took %u ms", dur);
    CHECK(ticks >= 40, "500 px move in only %d ticks", ticks);
    CHECK(mx < 100, "largest single report %d px", mx);

    /* no move: no report at all */
    hz_rng_t r;
    hz_seed(&r, 1);
    hz_path_t p;
    hz_path_plan(&p, &r, 0, 0);
    int16_t ox, oy;
    uint32_t w;
    CHECK(!hz_path_next(&p, &ox, &oy, &w), "zero move emitted something");
}

static void test_wheel(void) {
    hz_rng_t r;
    hz_seed(&r, 99);
    for (int n = -127; n <= 127; n += 7) {
        hz_wheel_t w;
        hz_wheel_plan(&w, &r, (int16_t)n);
        int sum = 0, count = 0;
        int8_t o;
        uint32_t wait;
        while (hz_wheel_next(&w, &r, &o, &wait)) {
            sum += o;
            count++;
            CHECK(o == 1 || o == -1, "wheel step %d", o);
            CHECK(wait >= 15 && wait <= 300, "wheel wait %u", wait);
        }
        CHECK(sum == n && count == abs(n), "wheel %d gave sum %d in %d", n, sum, count);
    }
}

int main(void) {
    test_key_timings();
    test_clicks();
    test_paths();
    test_wheel();
    if (failures) {
        fprintf(stderr, "test_humanize: %d failure(s)\n", failures);
        return 1;
    }
    printf("test_humanize: all passed\n");
    return 0;
}
