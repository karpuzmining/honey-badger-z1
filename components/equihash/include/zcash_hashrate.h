#ifndef ZCASH_HASHRATE_H_
#define ZCASH_HASHRATE_H_

#include <stdbool.h>
#include <stdint.h>

#define ZCASH_HR_SECONDS          3600u
#define ZCASH_HR_PENDING          128u
#define ZCASH_SOLUTIONS_PER_DIFF  8192.0

typedef struct {
    uint32_t second;
    uint32_t verified;
    uint32_t invalid;
    float solutions;
} zcash_hr_bucket_t;

typedef struct {
    bool used;
    uint32_t id;
    double difficulty;
} zcash_hr_pending_t;

typedef struct {
    bool started;
    int64_t start_us;
    zcash_hr_bucket_t buckets[ZCASH_HR_SECONDS];
    zcash_hr_pending_t pending[ZCASH_HR_PENDING];
    double total_solutions;
    double best_difficulty;
} zcash_hashrate_t;

typedef struct {
    double current;
    double rate_1m;
    double rate_10m;
    double rate_1h;
    double error_percentage;
    double total_solutions;
    double best_difficulty;
} zcash_hashrate_values_t;

/* Zcash mainnet difficulty 1 target is 2^243 - 1. Input is big-endian. */
double zcash_hashrate_target_difficulty(const uint8_t target_be[32]);
void zcash_hashrate_start(zcash_hashrate_t * h, int64_t now_us);
void zcash_hashrate_clear_pending(zcash_hashrate_t * h);
void zcash_hashrate_submit(zcash_hashrate_t * h, uint32_t id, double difficulty);
void zcash_hashrate_response(zcash_hashrate_t * h, uint32_t id, bool accepted, int64_t now_us);
void zcash_hashrate_solution(zcash_hashrate_t * h, bool valid, double difficulty, int64_t now_us);
void zcash_hashrate_get(const zcash_hashrate_t * h, int64_t now_us, zcash_hashrate_values_t * out);

#endif
