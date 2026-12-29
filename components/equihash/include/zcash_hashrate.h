#ifndef ZCASH_HASHRATE_H_
#define ZCASH_HASHRATE_H_

#include <stdbool.h>
#include <stdint.h>
#include <math.h>

#define ZCASH_HR_SECONDS          3600u
#define ZCASH_HR_PENDING          128u
#define ZCASH_SOLUTIONS_PER_DIFF  8192.0
/* BM1746 returns solutions at a fixed difficulty floor of 8. */
#define ZCASH_CHIP_DIFFICULTY     8.0
#define ZCASH_SOLUTIONS_PER_CHIP_RESULT (ZCASH_CHIP_DIFFICULTY * ZCASH_SOLUTIONS_PER_DIFF)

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
    uint64_t total_verified;
    double best_difficulty;
} zcash_hashrate_t;

typedef struct {
    /* Chip-output estimates in Sol/s. current is the 10-minute average. */
    double current;
    double rate_1m;
    double rate_10m;
    double rate_1h;
    /* Separate pool-credited estimates over the same windows. */
    double pool;
    double pool_1m;
    double pool_10m;
    double pool_1h;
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


/* Stock BM1746 output is approximately 55.6 kSol/s at 850 MHz. */
static inline double zcash_expected_hashrate(double frequency_mhz)
{
    if (!isfinite(frequency_mhz) || frequency_mhz <= 0.0) return 0.0;
    return 55600.0 * frequency_mhz / 850.0;
}

/* Use regulator output power, or measured core voltage times output current
 * if the regulator's power reading is unavailable. */
static inline double zcash_efficiency_j_per_ksol(double power_w, double core_mv,
                                                double current_ma, double hashrate)
{
    if (!isfinite(hashrate) || hashrate <= 0.0) return 0.0;
    if (!isfinite(power_w) || power_w <= 0.0) {
        power_w = (core_mv / 1000.0) * (current_ma / 1000.0);
    }
    if (!isfinite(power_w) || power_w <= 0.0) return 0.0;
    return power_w / (hashrate / 1000.0);
}

#endif
