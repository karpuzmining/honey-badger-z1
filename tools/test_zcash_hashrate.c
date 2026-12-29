#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "zcash_hashrate.h"
#include "zcash_stratum.h"

#define S 1000000LL

static void near(double actual, double expected)
{
    double tolerance = fabs(expected) * 0.00001;
    if (tolerance < 0.00001) tolerance = 0.00001;
    if (!isfinite(actual) || fabs(actual - expected) > tolerance) {
        fprintf(stderr, "expected %.6f, got %.6f\n", expected, actual);
        exit(1);
    }
}

static void target_for(double difficulty, uint8_t out[32])
{
    /* Convert difficulty to a big-endian byte target. */
    double t = ldexp(1.0, 243) / difficulty;
    for (int i = 0; i < 32; i++) {
        double unit = ldexp(1.0, 248 - 8 * i);
        double byte = floor(t / unit);
        if (byte > 255.0) byte = 255.0;
        out[i] = (uint8_t)byte;
        t -= byte * unit;
    }
}

static void clear(zcash_hashrate_t * h)
{
    memset(h, 0, sizeof(*h));
}

int main(void)
{
    zcash_hashrate_t * h = calloc(1, sizeof(*h));
    assert(h != NULL);
    zcash_hashrate_values_t v;
    zcash_hashrate_get(h, 10 * S, &v);
    near(v.current, 0);
    near(v.rate_1h, 0);

    uint8_t target[32];
    assert(zcash_stratum_parse_target_hex(
        "0008000000000000000000000000000000000000000000000000000000000000", target));
    near(zcash_hashrate_target_difficulty(target), 1);
    target_for(0.25, target);
    near(zcash_hashrate_target_difficulty(target), 0.25);
    memset(target, 0, sizeof(target));
    near(zcash_hashrate_target_difficulty(target), 0);
    near(zcash_hashrate_target_difficulty(NULL), 0);

    /* One difficulty-1 share is 8192 expected Equihash solutions. */
    int64_t start = 20 * S;
    zcash_hashrate_start(h, start);
    zcash_hashrate_submit(h, 3, 1);
    zcash_hashrate_response(h, 3, true, start + S);
    zcash_hashrate_response(h, 3, true, start + S); /* duplicate response */
    zcash_hashrate_get(h, start + 2 * S, &v);
    near(v.rate_1m, 4096);

    /* Rejected and unknown responses do not contribute. */
    zcash_hashrate_submit(h, 4, 10);
    zcash_hashrate_response(h, 4, false, start + 2 * S);
    zcash_hashrate_response(h, 99, true, start + 2 * S);
    zcash_hashrate_get(h, start + 2 * S, &v);
    near(v.rate_1m, 4096);

    /* Delayed acceptance keeps the difficulty at submission time. */
    clear(h);
    zcash_hashrate_start(h, 0);
    zcash_hashrate_submit(h, 5, 8);
    zcash_hashrate_submit(h, 6, 16);
    zcash_hashrate_response(h, 6, true, 5 * S);
    zcash_hashrate_response(h, 5, true, 6 * S);
    zcash_hashrate_get(h, 12 * S, &v);
    near(v.current, (8.0 + 16.0) * 8192.0 / 12.0);

    /* Pool reconnect discards unanswered shares but retains history. */
    zcash_hashrate_submit(h, 7, 16);
    zcash_hashrate_clear_pending(h);
    zcash_hashrate_response(h, 7, true, 12 * S);
    zcash_hashrate_get(h, 12 * S, &v);
    near(v.current, (8.0 + 16.0) * 8192.0 / 12.0);

    /* Synthetic 54 kSol/s, within stock 52-56 kSol/s at 880 mV / 850 MHz. */
    clear(h);
    zcash_hashrate_start(h, 0);
    target_for(54000.0 / 8192.0, target);
    double difficulty = zcash_hashrate_target_difficulty(target);
    for (int sec = 0; sec < 3600; sec++) {
        zcash_hashrate_submit(h, (uint32_t)sec + 3, difficulty);
        zcash_hashrate_response(h, (uint32_t)sec + 3, true, (int64_t)sec * S);
    }
    zcash_hashrate_get(h, 3599 * S + 999999, &v);
    near(v.rate_1m, 54000);
    near(v.rate_10m, 54000);
    near(v.rate_1h, 54000);
    printf("Stock cross-check: 1m %.3f, 10m %.3f, 1h %.3f kSol/s\n",
           v.rate_1m / 1000.0, v.rate_10m / 1000.0, v.rate_1h / 1000.0);

    /* Halving pool difficulty halves the work represented by each share. */
    clear(h);
    zcash_hashrate_start(h, 0);
    for (int sec = 0; sec < 600; sec++) {
        double d = sec < 540 ? 8.0 : 4.0;
        zcash_hashrate_submit(h, (uint32_t)sec + 3, d);
        zcash_hashrate_response(h, (uint32_t)sec + 3, true, (int64_t)sec * S);
    }
    zcash_hashrate_get(h, 600 * S, &v);
    /* Bucket window at second 600 is seconds 541..600. */
    near(v.rate_1m, 59.0 * 4.0 * 8192.0 / 60.0);
    near(v.rate_10m, (539.0 * 8.0 + 60.0 * 4.0) * 8192.0 / 600.0);

    /* Expire each rolling window and reuse ring buckets. */
    clear(h);
    zcash_hashrate_start(h, 0);
    zcash_hashrate_submit(h, 3, 8);
    zcash_hashrate_response(h, 3, true, 0);
    zcash_hashrate_get(h, 59 * S, &v);
    near(v.rate_1m, 8.0 * 8192.0 / 59.0);
    zcash_hashrate_get(h, 60 * S, &v);
    near(v.rate_1m, 0);
    near(v.rate_10m, 8.0 * 8192.0 / 60.0);
    zcash_hashrate_get(h, 600 * S, &v);
    near(v.rate_10m, 0);
    near(v.rate_1h, 8.0 * 8192.0 / 600.0);
    zcash_hashrate_get(h, 3600 * S, &v);
    near(v.rate_1h, 0);

    zcash_hashrate_submit(h, 4, 16);
    zcash_hashrate_response(h, 4, true, 3600 * S);
    zcash_hashrate_get(h, 3600 * S, &v);
    near(v.rate_1m, 16.0 * 8192.0 / 60.0);
    near(v.rate_10m, 16.0 * 8192.0 / 600.0);
    near(v.rate_1h, 16.0 * 8192.0 / 3600.0);

    /* A full pending table remains bounded and keeps the newest shares. */
    clear(h);
    zcash_hashrate_start(h, 0);
    for (uint32_t i = 3; i < 3 + ZCASH_HR_PENDING + 1; i++) {
        zcash_hashrate_submit(h, i, 8);
    }
    zcash_hashrate_response(h, 3, true, S);
    zcash_hashrate_get(h, S, &v);
    near(v.current, 0);
    zcash_hashrate_response(h, 3 + ZCASH_HR_PENDING, true, S);
    zcash_hashrate_get(h, S, &v);
    near(v.current, 8.0 * 8192.0);

    /* Dashboard statistics: only verified solutions set the best difficulty. */
    clear(h);
    zcash_hashrate_start(h, 0);
    zcash_hashrate_solution(h, true, 0.75, S);
    zcash_hashrate_solution(h, false, 1000, 2 * S);
    zcash_hashrate_solution(h, true, 12.5, 3 * S);
    zcash_hashrate_solution(h, true, 3, 4 * S);
    zcash_hashrate_submit(h, 3, 8);
    zcash_hashrate_response(h, 3, true, 4 * S);
    zcash_hashrate_get(h, 5 * S, &v);
    near(v.error_percentage, 25);
    near(v.best_difficulty, 12.5);
    near(v.total_solutions, 8 * 8192);
    zcash_hashrate_get(h, 100 * S, &v);
    near(v.error_percentage, 0);
    near(v.total_solutions, 8 * 8192);

    free(h);
    puts("Zcash hashrate tests passed");
    return 0;
}
