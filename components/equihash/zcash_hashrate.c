#include "zcash_hashrate.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

double zcash_hashrate_target_difficulty(const uint8_t target_be[32])
{
    if (target_be == NULL) return 0.0;
    double target = 0.0;
    for (unsigned i = 0; i < 32u; i++) {
        target = target * 256.0 + (double)target_be[i];
    }
    if (target <= 0.0) return 0.0;
    return ldexp(1.0, 243) / target;
}

void zcash_hashrate_start(zcash_hashrate_t * h, int64_t now_us)
{
    if (h != NULL && !h->started) {
        h->started = true;
        h->start_us = now_us;
    }
}

static zcash_hr_bucket_t * bucket_at(zcash_hashrate_t * h, int64_t now_us)
{
    if (h == NULL) return NULL;
    zcash_hashrate_start(h, now_us);
    if (now_us < h->start_us) return NULL;
    uint32_t sec = (uint32_t)((now_us - h->start_us) / 1000000LL);
    zcash_hr_bucket_t * b = &h->buckets[sec % ZCASH_HR_SECONDS];
    if (b->second != sec) {
        memset(b, 0, sizeof(*b));
        b->second = sec;
    }
    return b;
}

void zcash_hashrate_clear_pending(zcash_hashrate_t * h)
{
    if (h != NULL) memset(h->pending, 0, sizeof(h->pending));
}

void zcash_hashrate_submit(zcash_hashrate_t * h, uint32_t id, double difficulty)
{
    if (h == NULL || !isfinite(difficulty) || difficulty <= 0.0) return;
    zcash_hr_pending_t * free_slot = NULL;
    for (unsigned i = 0; i < ZCASH_HR_PENDING; i++) {
        zcash_hr_pending_t * p = &h->pending[i];
        if (p->used && p->id == id) {
            free_slot = p;
            break;
        }
        if (!p->used && free_slot == NULL) free_slot = p;
    }
    if (free_slot == NULL) {
        /* Pools normally answer in order; discard the oldest unanswered share. */
        free_slot = &h->pending[0];
        for (unsigned i = 1; i < ZCASH_HR_PENDING; i++) {
            if ((uint32_t)(id - h->pending[i].id) > (uint32_t)(id - free_slot->id)) {
                free_slot = &h->pending[i];
            }
        }
    }
    free_slot->used = true;
    free_slot->id = id;
    free_slot->difficulty = difficulty;
}

void zcash_hashrate_response(zcash_hashrate_t * h, uint32_t id, bool accepted, int64_t now_us)
{
    if (h == NULL) return;
    for (unsigned i = 0; i < ZCASH_HR_PENDING; i++) {
        zcash_hr_pending_t * p = &h->pending[i];
        if (p->used && p->id == id) {
            double difficulty = p->difficulty;
            p->used = false;
            if (accepted) {
                zcash_hr_bucket_t * b = bucket_at(h, now_us);
                if (b != NULL) {
                    h->total_solutions += difficulty * ZCASH_SOLUTIONS_PER_DIFF;
                    b->solutions += (float)(difficulty * ZCASH_SOLUTIONS_PER_DIFF);
                }
            }
            return;
        }
    }
}

void zcash_hashrate_solution(zcash_hashrate_t * h, bool valid, double difficulty, int64_t now_us)
{
    zcash_hr_bucket_t * b = bucket_at(h, now_us);
    if (b == NULL) return;
    if (valid) {
        b->verified++;
        h->total_verified++;
        if (isfinite(difficulty) && difficulty > h->best_difficulty) {
            h->best_difficulty = difficulty;
        }
    } else {
        b->invalid++;
    }
}

void zcash_hashrate_get(const zcash_hashrate_t * h, int64_t now_us, zcash_hashrate_values_t * out)
{
    if (out == NULL) return;
    memset(out, 0, sizeof(*out));
    if (h == NULL || !h->started || now_us < h->start_us) return;

    int64_t elapsed_us = now_us - h->start_us;
    uint32_t sec = (uint32_t)(elapsed_us / 1000000LL);
    double pool1 = 0.0, pool10 = 0.0, pool60 = 0.0;
    uint64_t chip1 = 0, chip10 = 0, chip60 = 0;
    uint32_t invalid = 0;

    /* Pool difficulty changes and reconnects do not reset these windows. */
    for (unsigned i = 0; i < ZCASH_HR_SECONDS; i++) {
        const zcash_hr_bucket_t * b = &h->buckets[i];
        if (b->second > sec) continue;
        uint32_t age = sec - b->second;
        if (age < 3600u) {
            chip60 += b->verified;
            pool60 += b->solutions;
        }
        if (age < 600u) {
            chip10 += b->verified;
            pool10 += b->solutions;
        }
        if (age < 60u) {
            chip1 += b->verified;
            pool1 += b->solutions;
            invalid += b->invalid;
        }
    }

    double elapsed = (double)elapsed_us / 1000000.0;
    if (elapsed < 1.0) elapsed = 1.0;
    double t1 = elapsed < 60.0 ? elapsed : 60.0;
    double t10 = elapsed < 600.0 ? elapsed : 600.0;
    double t60 = elapsed < 3600.0 ? elapsed : 3600.0;
    out->rate_1m = (double)chip1 * ZCASH_SOLUTIONS_PER_CHIP_RESULT / t1;
    out->rate_10m = (double)chip10 * ZCASH_SOLUTIONS_PER_CHIP_RESULT / t10;
    out->rate_1h = (double)chip60 * ZCASH_SOLUTIONS_PER_CHIP_RESULT / t60;
    out->current = out->rate_10m;
    out->pool_1m = pool1 / t1;
    out->pool_10m = pool10 / t10;
    out->pool_1h = pool60 / t60;
    out->pool = out->pool_10m;
    if ((double)chip1 + (double)invalid > 0.0) {
        out->error_percentage = 100.0 * (double)invalid / ((double)chip1 + (double)invalid);
    }
    out->total_solutions = (double)h->total_verified * ZCASH_SOLUTIONS_PER_CHIP_RESULT;
    out->best_difficulty = h->best_difficulty;
}
