#include "zcash_mining_task.h"

#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <pthread.h>

#include "cJSON.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_transport.h"
#include "esp_transport_ssl.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/idf_additions.h"

#include "bm1746.h"
#include "bm1746_protocol.h"
#include "bm1746_tmp451.h"
#include "equihash_verify.h"
#include "equihash_zcash.h"
#include "global_state.h"
#include "nvs_config.h"
#include "utils.h"
#include "pool.h"
#include "stratum_api.h"
#include "stratum_socket.h"
#include "stratum_task.h"
#include "zcash_stratum.h"
#include "zcash_hashrate.h"

static const char * TAG = "zcash_miner";

#define ZCASH_JOB_RING_SIZE          32u
#define ZCASH_RX_LINE_BUF_SIZE       4096u
#define ZCASH_SUBMIT_BUF_SIZE        3584u
#define ZCASH_WORK_ROLL_INTERVAL_US  6000000LL
#define ZCASH_TMP451_POLL_US         5000000LL
#define ZCASH_TMP451_STEP_GAP_US     60000LL
#define ZCASH_PARSER_STATS_LOG_US    30000000LL
#define ZCASH_RECONNECT_DELAY_MS     3000u

typedef struct {
    bool valid;
    uint8_t asic_job_id;
    zcash_stratum_job_t job;
    uint8_t header140[ZCASH_POW_HEADER_LEN];
    uint8_t target_be[ZCASH_STRATUM_TARGET_LEN];
    uint8_t nonce1_len;
    uint8_t nonce2_len;
} zcash_dispatched_job_t;

typedef struct {
    GlobalState * gs;
    uint16_t pool_idx;
    esp_transport_handle_t transport;
    bool subscribed;
    bool authorized;
    bool has_target;
    bool has_job;

    uint32_t next_msg_id;
    uint32_t subscribe_id;
    uint32_t authorize_id;
    uint32_t suggest_id;
    uint32_t last_submit_id;
    uint32_t clean_generation;

    uint8_t nonce1[ZCASH_STRATUM_BM1746_MAX_NONCE1];
    size_t nonce1_len;
    size_t nonce2_len;
    uint64_t nonce2_counter;
    uint8_t next_asic_job_id;

    uint8_t target_be[ZCASH_STRATUM_TARGET_LEN];
    zcash_stratum_job_t current_job;
    zcash_dispatched_job_t job_ring[ZCASH_JOB_RING_SIZE];

    int64_t last_dispatch_us;
    int64_t last_tmp451_us;
    uint8_t tmp451_step;
    bool tmp451_seq_active;
    int64_t last_tmp451_step_us;
    bool dispatch_pending;
    uint32_t dispatch_count;
    int64_t last_parser_log_us;
    bool asic_was_initialized;
    bool first_job_sent;

    uint32_t invalid_solutions;
    uint32_t below_target_solutions;
    uint32_t unknown_job_solutions;
    int64_t current_job_received_us;
    bool current_job_dispatched;

    char * submit_buf;
    char * rx_buf;
    size_t rx_len;
} zcash_session_t;

static zcash_hashrate_t * s_hashrate;
static pthread_mutex_t s_hashrate_lock = PTHREAD_MUTEX_INITIALIZER;

#define ZCASH_SOLUTION_QUEUE_LEN 32u
#define ZCASH_SHARE_TASK_PRIORITY 14

typedef struct {
    bm1746_solution_t sol;
    zcash_dispatched_job_t job;
    bool has_prev_header;
    zcash_dispatched_job_t prev_job;
    uint32_t session_generation;
    uint32_t clean_generation;
} zcash_queued_solution_t;

static zcash_verify_stats_t s_verify_stats;
static pthread_mutex_t s_verify_stats_lock = PTHREAD_MUTEX_INITIALIZER;

static pthread_mutex_t s_pipeline_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t s_worker_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t s_submission_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t s_tls_lock = PTHREAD_MUTEX_INITIALIZER;
static QueueHandle_t s_solution_queue = NULL;
static zcash_queued_solution_t * s_rx_item = NULL;
static zcash_queued_solution_t * s_worker_item = NULL;
static zcash_session_t * s_pipeline_session = NULL;
static bool s_pipeline_active = false;
static uint32_t s_pipeline_generation = 0;
static uint32_t s_queue_dropped = 0;

void zcash_hashrate_refresh(GlobalState * gs)
{
    if (gs == NULL) return;
    zcash_hashrate_values_t v = {0};
    pthread_mutex_lock(&s_hashrate_lock);
    zcash_hashrate_get(s_hashrate, esp_timer_get_time(), &v);
    pthread_mutex_unlock(&s_hashrate_lock);

    gs->SYSTEM_MODULE.hashrate_1m = (float)v.rate_1m;
    gs->SYSTEM_MODULE.hashrate_10m = (float)v.rate_10m;
    gs->SYSTEM_MODULE.hashrate_1h = (float)v.rate_1h;
    gs->SYSTEM_MODULE.error_percentage = (float)v.error_percentage;
    uint64_t best = (uint64_t)fmin(v.best_difficulty, 9007199254740991.0);
    gs->SYSTEM_MODULE.best_session_nonce_diff = best;
    if (best > gs->SYSTEM_MODULE.best_nonce_diff) {
        gs->SYSTEM_MODULE.best_nonce_diff = best;
        nvs_config_set_u64(NVS_CONFIG_BEST_DIFF, best);
        suffixString(best, gs->SYSTEM_MODULE.best_diff_string, DIFF_STRING_SIZE, 0);
    }
    bool active = gs->ASIC_initalized && BM1746_work_enabled() &&
                  gs->SYSTEM_MODULE.is_connected && !gs->SYSTEM_MODULE.mining_paused;
    gs->SYSTEM_MODULE.current_hashrate = active ? (float)v.current : 0.0f;
}

void zcash_hashrate_get_values(zcash_hashrate_values_t * out)
{
    pthread_mutex_lock(&s_hashrate_lock);
    zcash_hashrate_get(s_hashrate, esp_timer_get_time(), out);
    pthread_mutex_unlock(&s_hashrate_lock);
}

static bool zcash_should_shutdown(void)
{
    return stratum_reconnect_requested();
}

static bool session_uses_tls(const zcash_session_t * s)
{
    return s->gs->SYSTEM_MODULE.pools[s->pool_idx].tls != 0;
}

static void zcash_clear_job_ring(zcash_session_t * s)
{
    pthread_mutex_lock(&s_pipeline_lock);
    for (size_t i = 0; i < ZCASH_JOB_RING_SIZE; i++) {
        s->job_ring[i].valid = false;
    }
    s->clean_generation++;
    pthread_mutex_unlock(&s_pipeline_lock);
}

static bool zcash_send_line(zcash_session_t * s, const char * line, size_t len)
{
    if (s->transport == NULL || line == NULL || len == 0u) {
        return false;
    }
    bool tls = session_uses_tls(s);
    if (tls) pthread_mutex_lock(&s_tls_lock);
    bool sent = stratum_socket_send_all(s->transport, line, (int)len) == (int)len;
    if (tls) pthread_mutex_unlock(&s_tls_lock);
    return sent;
}

static bool zcash_dispatch_current_job(zcash_session_t * s)
{
    if (!s->subscribed || !s->authorized || !s->has_target || !s->has_job) {
        return false;
    }
    if (s->gs != NULL && !s->gs->ASIC_initalized) {
        return false;
    }
    if (!BM1746_work_enabled()) {
        s->dispatch_pending = true;
        return false;
    }
    if (!zcash_stratum_validate_extranonce(s->nonce1_len, s->nonce2_len)) {
        return false;
    }

    uint8_t nonce2[ZCASH_HEADER_NONCE_LEN];
    memset(nonce2, 0, sizeof(nonce2));

    /*
     * Write our rolling 64-bit counter into the leading bytes of nonce2,
     * leaving the final 4 bytes (header[136..139]) zero for the BM1746 to patch.
     */
    uint64_t c = s->nonce2_counter++;
    size_t writable = (s->nonce2_len > BM1746_HEADER_NONCE_PATCH_LEN)
        ? (s->nonce2_len - BM1746_HEADER_NONCE_PATCH_LEN)
        : 0u;
    if (writable > sizeof(c)) {
        writable = sizeof(c);
    }
    for (size_t i = 0; i < writable; i++) {
        nonce2[i] = (uint8_t)((c >> (i * 8u)) & 0xFFu);
    }

    uint8_t asic_job_id = s->next_asic_job_id & 0x7Fu;
    s->next_asic_job_id = (uint8_t)((s->next_asic_job_id + 1u) & 0x7Fu);

    zcash_dispatched_job_t * slot = &s->job_ring[asic_job_id % ZCASH_JOB_RING_SIZE];
    uint8_t header[ZCASH_POW_HEADER_LEN];
    if (!zcash_stratum_build_header(&s->current_job,
                                    s->nonce1, s->nonce1_len,
                                    nonce2, s->nonce2_len,
                                    header)) {
        ESP_LOGW(TAG, "Failed to build 140-byte Zcash PoW header");
        return false;
    }

    pthread_mutex_lock(&s_pipeline_lock);
    memcpy(slot->header140, header, sizeof(header));
    slot->valid = true;
    slot->asic_job_id = asic_job_id;
    slot->job = s->current_job;
    memcpy(slot->target_be, s->target_be, ZCASH_STRATUM_TARGET_LEN);
    slot->nonce1_len = (uint8_t)s->nonce1_len;
    slot->nonce2_len = (uint8_t)s->nonce2_len;
    pthread_mutex_unlock(&s_pipeline_lock);

    if (!BM1746_send_zcash_header(asic_job_id, slot->header140)) {
        s->dispatch_pending = true;
        return false;
    }

    pthread_mutex_lock(&s_hashrate_lock);
    zcash_hashrate_start(s_hashrate, esp_timer_get_time());
    pthread_mutex_unlock(&s_hashrate_lock);

    /* The serialized Zcash header stores nBits in little-endian order. */
    const uint8_t * bits = slot->header140 + 104;
    uint32_t mantissa = (uint32_t)bits[0] | ((uint32_t)bits[1] << 8) | ((uint32_t)bits[2] << 16);
    if (mantissa > 0u) {
        double network_target = ldexp((double)mantissa, 8 * ((int)bits[3] - 3));
        double network_diff = ldexp(1.0, 243) / network_target;
        if (isfinite(network_diff) && network_diff > 0.0 && network_diff < 1.8e19 &&
            (uint64_t)network_diff != s->gs->network_nonce_diff) {
            s->gs->network_nonce_diff = (uint64_t)network_diff;
            suffixString((uint64_t)network_diff,
                         s->gs->network_diff_string, DIFF_STRING_SIZE, 0);
        }
    }

    s->dispatch_pending = false;
    s->dispatch_count++;
    s->last_dispatch_us = esp_timer_get_time();
    if (!s->current_job_dispatched) {
        s->current_job_dispatched = true;
        ESP_LOGI(TAG, "Zcash pool job first dispatched (asic job id=%u, clean=%d, age=%lld ms)",
                 (unsigned)asic_job_id, s->current_job.clean_jobs ? 1 : 0,
                 (long long)((s->last_dispatch_us - s->current_job_received_us) / 1000));
    }
    if (!s->first_job_sent) {
        s->first_job_sent = true;
        ESP_LOGI(TAG, "First Zcash job dispatched to BM1746 (asic job id=%u)", (unsigned)asic_job_id);
    } else if (s->dispatch_count <= 5u || (s->dispatch_count % 15u) == 0u) {
        ESP_LOGI(TAG, "Zcash job dispatched to BM1746 (asic job id=%u, dispatch count=%lu)",
                 (unsigned)asic_job_id, (unsigned long)s->dispatch_count);
    }
    return true;
}

static bool queued_solution_stale(zcash_session_t * s, const zcash_queued_solution_t * item)
{
    pthread_mutex_lock(&s_pipeline_lock);
    bool stale = !s_pipeline_active || item->session_generation != s_pipeline_generation ||
                 item->clean_generation != s->clean_generation;
    pthread_mutex_unlock(&s_pipeline_lock);
    return stale;
}

/* Runs in the UART receive task: snapshot the job and enqueue only. */
static void enqueue_bm1746_solution(const bm1746_solution_t * sol, void * ctx)
{
    zcash_session_t * s = (zcash_session_t *)ctx;
    if (s == NULL || sol == NULL) return;

    pthread_mutex_lock(&s_pipeline_lock);
    if (s_pipeline_active && s_pipeline_session == s) {
        const zcash_dispatched_job_t * slot = &s->job_ring[sol->job_id % ZCASH_JOB_RING_SIZE];
        if (!slot->valid || slot->asic_job_id != sol->job_id) {
            __atomic_add_fetch(&s->unknown_job_solutions, 1u, __ATOMIC_RELAXED);
        } else {
            s_rx_item->sol = *sol;
            s_rx_item->job = *slot;
            uint8_t prev_id = (uint8_t)((sol->job_id - 1u) & 0x7Fu);
            const zcash_dispatched_job_t * prev_slot = &s->job_ring[prev_id % ZCASH_JOB_RING_SIZE];
            s_rx_item->has_prev_header = prev_slot->valid && prev_slot->asic_job_id == prev_id;
            if (s_rx_item->has_prev_header) {
                s_rx_item->prev_job = *prev_slot;
            }
            s_rx_item->session_generation = s_pipeline_generation;
            s_rx_item->clean_generation = s->clean_generation;
            if (xQueueSend(s_solution_queue, s_rx_item, 0) != pdTRUE) {
                __atomic_add_fetch(&s_queue_dropped, 1u, __ATOMIC_RELAXED);
            }
        }
    } else {
        __atomic_add_fetch(&s_queue_dropped, 1u, __ATOMIC_RELAXED);
    }
    pthread_mutex_unlock(&s_pipeline_lock);
}

static const char * verify_reason_name(equihash_verify_reason_t reason)
{
    switch (reason) {
    case EQUIHASH_VERIFY_OK:         return "ok";
    case EQUIHASH_VERIFY_BAD_FORMAT: return "bad_format";
    case EQUIHASH_VERIFY_ORDER:      return "order";
    case EQUIHASH_VERIFY_DUPLICATE:  return "duplicate";
    case EQUIHASH_VERIFY_COLLISION:  return "collision";
    default:                         return "unknown";
    }
}

static void record_verify_diag(const equihash_verify_diag_t * diag,
                               bool canon_ok, bool prev_job_ok, bool subnonce_ok)
{
    pthread_mutex_lock(&s_verify_stats_lock);
    switch (diag->reason) {
    case EQUIHASH_VERIFY_OK:         s_verify_stats.ok++; break;
    case EQUIHASH_VERIFY_BAD_FORMAT: s_verify_stats.bad_format++; break;
    case EQUIHASH_VERIFY_ORDER:      s_verify_stats.order++; break;
    case EQUIHASH_VERIFY_DUPLICATE:  s_verify_stats.duplicate++; break;
    case EQUIHASH_VERIFY_COLLISION:
        s_verify_stats.collision++;
        if (diag->fail_level >= 1u && diag->fail_level <= 9u) {
            s_verify_stats.fail_level[diag->fail_level - 1u]++;
        }
        break;
    default: break;
    }
    if (canon_ok) s_verify_stats.order_canonicalizable++;
    if (prev_job_ok) s_verify_stats.prev_job_match++;
    if (subnonce_ok) s_verify_stats.subnonce_match++;
    pthread_mutex_unlock(&s_verify_stats_lock);
}

void zcash_get_verify_stats(zcash_verify_stats_t * out)
{
    if (out == NULL) return;
    pthread_mutex_lock(&s_verify_stats_lock);
    *out = s_verify_stats;
    pthread_mutex_unlock(&s_verify_stats_lock);
}

/* The previous dispatch remains usable until the pool clears jobs, the session
 * changes, or its ring entry is replaced by newer work. */
static bool previous_dispatch_valid(zcash_session_t * s, const zcash_queued_solution_t * item)
{
    if (!item->has_prev_header) return false;
    pthread_mutex_lock(&s_pipeline_lock);
    const zcash_dispatched_job_t * live =
        &s->job_ring[item->prev_job.asic_job_id % ZCASH_JOB_RING_SIZE];
    bool valid = s_pipeline_active &&
        item->session_generation == s_pipeline_generation &&
        item->clean_generation == s->clean_generation &&
        live->valid && live->asic_job_id == item->prev_job.asic_job_id &&
        memcmp(live->header140, item->prev_job.header140, sizeof(live->header140)) == 0 &&
        strcmp(live->job.job_id, item->prev_job.job.job_id) == 0 &&
        strcmp(live->job.ntime_hex, item->prev_job.job.ntime_hex) == 0;
    pthread_mutex_unlock(&s_pipeline_lock);
    return valid;
}

static void process_bm1746_solution(zcash_session_t * s, const zcash_queued_solution_t * item)
{
    const bm1746_solution_t * sol = &item->sol;
    ESP_LOGD(TAG, "BM1746 solution received (asic job id=%u)", (unsigned)sol->job_id);

    const zcash_dispatched_job_t * slot = &item->job;
    if (queued_solution_stale(s, item)) {
        __atomic_add_fetch(&s->unknown_job_solutions, 1u, __ATOMIC_RELAXED);
        ESP_LOGD(TAG, "Dropping solution for stale/unknown job_id=%u", (unsigned)sol->job_id);
        return;
    }

    uint8_t header140[ZCASH_POW_HEADER_LEN];
    memcpy(header140, slot->header140, sizeof(header140));
    bm1746_apply_solution_nonce(header140, sol);

    equihash_verify_diag_t diag;
    bool recovered = false;
    if (!equihash_zcash_verify_solution_diag(header140, sol->solution, &diag)) {
        bool canon_ok = false;
        bool prev_job_ok = false;
        bool subnonce_ok = false;
        if (diag.reason == EQUIHASH_VERIFY_ORDER) {
            static uint8_t canon_sol[ZCASH_SOLUTION_LEN];
            if (equihash_zcash_canonicalize_solution(sol->solution, canon_sol)) {
                canon_ok = equihash_zcash_verify_solution(header140, canon_sol);
            }
        } else if (diag.reason == EQUIHASH_VERIFY_COLLISION && diag.fail_level == 1u) {
            if (item->has_prev_header) {
                uint8_t prev_hdr[ZCASH_POW_HEADER_LEN];
                memcpy(prev_hdr, item->prev_job.header140, sizeof(prev_hdr));
                bm1746_apply_solution_nonce(prev_hdr, sol);
                prev_job_ok = equihash_zcash_verify_solution(prev_hdr, sol->solution);
            }
            if (!prev_job_ok) {
                uint8_t alt_hdr[ZCASH_POW_HEADER_LEN];
                memcpy(alt_hdr, slot->header140, sizeof(alt_hdr));
                memcpy(alt_hdr + BM1746_HEADER_NONCE_PATCH_OFF, sol->subnonce4, BM1746_HEADER_NONCE_PATCH_LEN);
                subnonce_ok = equihash_zcash_verify_solution(alt_hdr, sol->solution);
            }
        }
        if (prev_job_ok && previous_dispatch_valid(s, item)) {
            /* The ASIC tagged this solution with the next dispatch. Submit it
             * with the pool job, header, target and nonce layout it verifies against. */
            slot = &item->prev_job;
            memcpy(header140, slot->header140, sizeof(header140));
            bm1746_apply_solution_nonce(header140, sol);
            recovered = true;
            diag.reason = EQUIHASH_VERIFY_OK;
            record_verify_diag(&diag, false, true, false);
            pthread_mutex_lock(&s_verify_stats_lock);
            s_verify_stats.prev_job_recovered++;
            pthread_mutex_unlock(&s_verify_stats_lock);
            ESP_LOGD(TAG, "Recovered BM1746 solution for previous ASIC job id=%u",
                     (unsigned)slot->asic_job_id);
        } else {
            record_verify_diag(&diag, canon_ok, prev_job_ok, subnonce_ok);
            s->invalid_solutions++;
            pthread_mutex_lock(&s_hashrate_lock);
            zcash_hashrate_solution(s_hashrate, false, 0.0, esp_timer_get_time());
            pthread_mutex_unlock(&s_hashrate_lock);
            ESP_LOGW(TAG, "Rejected invalid Equihash (200,9) solution from BM1746 (total=%lu, reason=%s, level=%u, idx=%u, canon=%d, prev=%d, sub=%d)",
                     (unsigned long)s->invalid_solutions, verify_reason_name(diag.reason),
                     (unsigned)diag.fail_level, (unsigned)diag.fail_index,
                     canon_ok ? 1 : 0, prev_job_ok ? 1 : 0, subnonce_ok ? 1 : 0);
            return;
        }
    }

    if (!recovered) {
        record_verify_diag(&diag, false, false, false);
    }
    ESP_LOGD(TAG, "BM1746 solution verified (Equihash 200,9, asic job id=%u)", (unsigned)sol->job_id);

    uint8_t hash_be[ZCASH_STRATUM_TARGET_LEN];
    equihash_zcash_block_hash_be(header140, sol->solution, hash_be);
    double solution_difficulty = zcash_hashrate_target_difficulty(hash_be);
    pthread_mutex_lock(&s_hashrate_lock);
    zcash_hashrate_solution(s_hashrate, true, solution_difficulty, esp_timer_get_time());
    pthread_mutex_unlock(&s_hashrate_lock);
    if (!zcash_stratum_hash_meets_target(hash_be, slot->target_be)) {
        __atomic_add_fetch(&s->below_target_solutions, 1u, __ATOMIC_RELAXED);
        return;
    }

    uint8_t nonce2[ZCASH_HEADER_NONCE_LEN];
    if (!zcash_stratum_extract_nonce2(header140, slot->nonce1_len, nonce2, slot->nonce2_len)) {
        ESP_LOGW(TAG, "Failed to extract nonce2 for verified share");
        return;
    }

    pthread_mutex_lock(&s_submission_lock);
    if (queued_solution_stale(s, item) || (recovered && !previous_dispatch_valid(s, item))) {
        pthread_mutex_unlock(&s_submission_lock);
        __atomic_add_fetch(&s->unknown_job_solutions, 1u, __ATOMIC_RELAXED);
        return;
    }

    const PoolConfig * pool = &s->gs->SYSTEM_MODULE.pools[s->pool_idx];
    uint32_t msg_id = s->next_msg_id++;
    size_t len = zcash_stratum_format_submit(s->submit_buf, ZCASH_SUBMIT_BUF_SIZE,
                                             msg_id,
                                             pool->user ? pool->user : "",
                                             slot->job.job_id,
                                             slot->job.ntime_hex,
                                             nonce2, slot->nonce2_len,
                                             sol->solution);
    if (len == 0u) {
        pthread_mutex_unlock(&s_submission_lock);
        ESP_LOGW(TAG, "Failed to format mining.submit JSON");
        return;
    }

    POOL_timing_record(s->gs, s->pool_idx, msg_id, (uint64_t)esp_timer_get_time());
    if (zcash_send_line(s, s->submit_buf, len)) {
        s->last_submit_id = msg_id;
        pthread_mutex_lock(&s_hashrate_lock);
        /* Pool-credited difficulty: the last run showed the pool credits only
         * the difficulty it assigned, even when that is below the chip floor. */
        zcash_hashrate_submit(s_hashrate, msg_id, zcash_hashrate_target_difficulty(slot->target_be));
        pthread_mutex_unlock(&s_hashrate_lock);
        POOL_notify_submitted_share(s->gs, s->pool_idx);
        ESP_LOGI(TAG, "Submitted verified Zcash Equihash share (id=%lu, job=%s)",
                 (unsigned long)msg_id, slot->job.job_id);
    } else {
        ESP_LOGW(TAG, "Failed to send mining.submit over pool socket");
    }
    pthread_mutex_unlock(&s_submission_lock);
}


static void zcash_share_task(void * arg)
{
    zcash_session_t * s = (zcash_session_t *)arg;
    for (;;) {
        if (xQueueReceive(s_solution_queue, s_worker_item, portMAX_DELAY) != pdTRUE) {
            continue;
        }
        pthread_mutex_lock(&s_worker_lock);
        pthread_mutex_lock(&s_pipeline_lock);
        bool current = s_pipeline_active && s_pipeline_session == s &&
                       s_worker_item->session_generation == s_pipeline_generation;
        pthread_mutex_unlock(&s_pipeline_lock);
        if (current) {
            process_bm1746_solution(s, s_worker_item);
        }
        pthread_mutex_unlock(&s_worker_lock);
    }
}

static bool zcash_pipeline_start(zcash_session_t * s)
{
    if (s_solution_queue == NULL) {
        s_solution_queue = xQueueCreateWithCaps(ZCASH_SOLUTION_QUEUE_LEN,
                                                sizeof(zcash_queued_solution_t),
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (s_rx_item == NULL) {
        s_rx_item = heap_caps_calloc(1, sizeof(*s_rx_item), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (s_worker_item == NULL) {
        s_worker_item = heap_caps_calloc(1, sizeof(*s_worker_item), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    }
    if (s_solution_queue == NULL || s_rx_item == NULL || s_worker_item == NULL) {
        return false;
    }
    if (!BM1746_rx_start()) {
        return false;
    }
    static bool worker_started = false;
    if (!worker_started) {
        if (xTaskCreatePinnedToCoreWithCaps(zcash_share_task, "zcash_share", 16384, s,
                                            ZCASH_SHARE_TASK_PRIORITY, NULL, BM1746_RX_CORE,
                                            MALLOC_CAP_SPIRAM) != pdPASS) {
            return false;
        }
        worker_started = true;
    }
    BM1746_rx_bind(enqueue_bm1746_solution, s);
    return true;
}

static void zcash_pipeline_attach(zcash_session_t * s)
{
    pthread_mutex_lock(&s_pipeline_lock);
    s_pipeline_generation++;
    s_pipeline_session = s;
    s_pipeline_active = true;
    pthread_mutex_unlock(&s_pipeline_lock);
}

static void zcash_pipeline_detach(void)
{
    pthread_mutex_lock(&s_pipeline_lock);
    s_pipeline_active = false;
    s_pipeline_generation++;
    s_pipeline_session = NULL;
    pthread_mutex_unlock(&s_pipeline_lock);

    /* Finish any in-progress submission before closing the pool transport. */
    pthread_mutex_lock(&s_worker_lock);
    pthread_mutex_unlock(&s_worker_lock);
}

void zcash_get_pipeline_stats(zcash_pipeline_stats_t * out)
{
    if (out == NULL) return;
    out->queue_dropped = __atomic_load_n(&s_queue_dropped, __ATOMIC_RELAXED);
    out->queue_depth = s_solution_queue != NULL ? (uint32_t)uxQueueMessagesWaiting(s_solution_queue) : 0u;
    out->queue_capacity = ZCASH_SOLUTION_QUEUE_LEN;
}

static void handle_stratum_json_line(zcash_session_t * s, const char * line)
{
    cJSON * root = cJSON_Parse(line);
    if (root == NULL) {
        return;
    }

    const cJSON * method_item = cJSON_GetObjectItemCaseSensitive(root, "method");
    if (cJSON_IsString(method_item) && method_item->valuestring != NULL) {
        const char * method = method_item->valuestring;
        const cJSON * params = cJSON_GetObjectItemCaseSensitive(root, "params");

        if (strcmp(method, "mining.set_target") == 0 && cJSON_IsArray(params)) {
            const cJSON * t0 = cJSON_GetArrayItem(params, 0);
            if (cJSON_IsString(t0) && t0->valuestring != NULL) {
                if (zcash_stratum_parse_target_hex(t0->valuestring, s->target_be)) {
                    s->has_target = true;
                    double difficulty = zcash_hashrate_target_difficulty(s->target_be);
                    POOL_set_difficulty(s->gs, s->pool_idx, difficulty);
                    ESP_LOGI(TAG, "Updated Zcash pool target (difficulty=%.3f)", difficulty);
                } else {
                    ESP_LOGW(TAG, "Malformed mining.set_target parameter");
                }
            }
        } else if (strcmp(method, "mining.notify") == 0 && cJSON_IsArray(params) &&
                   cJSON_GetArraySize(params) >= 8) {
            const cJSON * p0 = cJSON_GetArrayItem(params, 0);
            const cJSON * p1 = cJSON_GetArrayItem(params, 1);
            const cJSON * p2 = cJSON_GetArrayItem(params, 2);
            const cJSON * p3 = cJSON_GetArrayItem(params, 3);
            const cJSON * p4 = cJSON_GetArrayItem(params, 4);
            const cJSON * p5 = cJSON_GetArrayItem(params, 5);
            const cJSON * p6 = cJSON_GetArrayItem(params, 6);
            const cJSON * p7 = cJSON_GetArrayItem(params, 7);

            if (cJSON_IsString(p0) && cJSON_IsString(p1) && cJSON_IsString(p2) &&
                cJSON_IsString(p3) && cJSON_IsString(p4) && cJSON_IsString(p5) &&
                cJSON_IsString(p6) && cJSON_IsBool(p7)) {
                zcash_stratum_job_t parsed;
                if (zcash_stratum_parse_notify_fields(p0->valuestring,
                                                      p1->valuestring,
                                                      p2->valuestring,
                                                      p3->valuestring,
                                                      p4->valuestring,
                                                      p5->valuestring,
                                                      p6->valuestring,
                                                      cJSON_IsTrue(p7),
                                                      &parsed)) {
                    if (parsed.clean_jobs) {
                        zcash_clear_job_ring(s);
                    }
                    s->current_job = parsed;
                    s->has_job = true;
                    s->current_job_received_us = esp_timer_get_time();
                    s->current_job_dispatched = false;
                    POOL_notify_work_received(s->gs, s->pool_idx);
                    /* Always dispatch the new job. If init owns the UART right
                     * now, remember it and dispatch as soon as it is released. */
                    if (BM1746_uart_is_reserved() || (s->gs != NULL && !s->gs->ASIC_initalized)) {
                        s->dispatch_pending = true;
                    } else if (!zcash_dispatch_current_job(s)) {
                        s->dispatch_pending = true;
                    } else {
                        s->dispatch_pending = false;
                    }
                } else {
                    ESP_LOGW(TAG, "Failed to parse Zcash mining.notify fields");
                }
            }
        }

        cJSON_Delete(root);
        return;
    }

    const cJSON * id_item = cJSON_GetObjectItemCaseSensitive(root, "id");
    const cJSON * result_item = cJSON_GetObjectItemCaseSensitive(root, "result");
    const cJSON * error_item = cJSON_GetObjectItemCaseSensitive(root, "error");

    if (!cJSON_IsNumber(id_item)) {
        cJSON_Delete(root);
        return;
    }
    uint32_t msg_id = (uint32_t)id_item->valuedouble;

    if (msg_id == s->subscribe_id) {
        if (cJSON_IsArray(result_item) && cJSON_GetArraySize(result_item) >= 2) {
            const cJSON * n1 = cJSON_GetArrayItem(result_item, 1);
            if (cJSON_IsString(n1) && n1->valuestring != NULL) {
                size_t hex_len = strlen(n1->valuestring);
                size_t byte_len = hex_len / 2u;
                size_t n2_len = (byte_len <= ZCASH_HEADER_NONCE_LEN)
                    ? (ZCASH_HEADER_NONCE_LEN - byte_len)
                    : 0u;
                if ((hex_len % 2u) == 0u &&
                    zcash_stratum_validate_extranonce(byte_len, n2_len) &&
                    zcash_hex_decode(n1->valuestring, s->nonce1, byte_len)) {
                    s->nonce1_len = byte_len;
                    s->nonce2_len = n2_len;
                    s->subscribed = true;
                    ESP_LOGI(TAG, "Zcash Stratum subscribed (nonce1=%u B, nonce2=%u B)",
                             (unsigned)s->nonce1_len, (unsigned)s->nonce2_len);
                } else {
                    ESP_LOGE(TAG, "Unsupported Zcash Stratum extranonce1 length (%u hex chars)",
                             (unsigned)hex_len);
                }
            }
        }
    } else if (msg_id == s->authorize_id) {
        if (cJSON_IsBool(result_item) && cJSON_IsTrue(result_item)) {
            s->authorized = true;
            ESP_LOGI(TAG, "Zcash Stratum worker authorized");
        } else {
            ESP_LOGE(TAG, "Zcash Stratum authorization rejected");
            POOL_set_error(s->gs, s->pool_idx, "Authorization rejected");
        }
    } else if (s->suggest_id != 0u && msg_id == s->suggest_id) {
        if (error_item != NULL && !cJSON_IsNull(error_item)) {
            ESP_LOGW(TAG, "Pool declined suggested difficulty %u; using the pool's target",
                     (unsigned)ZCASH_STRATUM_CHIP_DIFFICULTY);
        } else {
            ESP_LOGI(TAG, "Pool answered mining.suggest_difficulty %u; using the pool's target",
                     (unsigned)ZCASH_STRATUM_CHIP_DIFFICULTY);
        }
    } else if (msg_id >= 3u) {
        pthread_mutex_lock(&s_submission_lock);
        float rt_ms = POOL_timing_calculate_ms(s->gs, s->pool_idx, msg_id, (uint64_t)esp_timer_get_time());
        if (rt_ms >= 0.0f) {
            POOL_record_response_time(s->gs, s->pool_idx, rt_ms, 1u);
        }
        pthread_mutex_lock(&s_hashrate_lock);
        zcash_hashrate_response(s_hashrate, msg_id,
                                cJSON_IsBool(result_item) && cJSON_IsTrue(result_item),
                                esp_timer_get_time());
        pthread_mutex_unlock(&s_hashrate_lock);
        if (cJSON_IsBool(result_item) && cJSON_IsTrue(result_item)) {
            POOL_notify_accepted_share(s->gs, s->pool_idx);
            ESP_LOGI(TAG, "Zcash share accepted (id=%lu)", (unsigned long)msg_id);
        } else {
            const char * reason = "Rejected";
            if (cJSON_IsArray(error_item) && cJSON_GetArraySize(error_item) >= 2) {
                const cJSON * msg = cJSON_GetArrayItem(error_item, 1);
                if (cJSON_IsString(msg) && msg->valuestring != NULL) {
                    reason = msg->valuestring;
                }
            }
            POOL_notify_rejected_share(s->gs, s->pool_idx, reason);
            ESP_LOGW(TAG, "Zcash share rejected (id=%lu): %s", (unsigned long)msg_id, reason);
        }
        pthread_mutex_unlock(&s_submission_lock);
    }

    cJSON_Delete(root);
}

static bool poll_stratum_rx(zcash_session_t * s)
{
    int ready = esp_transport_poll_read(s->transport, 10);
    if (ready < 0) {
        return false;
    }
    if (ready == 0) {
        return true;
    }

    if (s->rx_len >= ZCASH_RX_LINE_BUF_SIZE - 1u) {
        s->rx_len = 0u;
    }

    bool tls = session_uses_tls(s);
    if (tls) pthread_mutex_lock(&s_tls_lock);
    int n = esp_transport_read(s->transport,
                               s->rx_buf + s->rx_len,
                               (int)(ZCASH_RX_LINE_BUF_SIZE - 1u - s->rx_len),
                               50);
    if (tls) pthread_mutex_unlock(&s_tls_lock);
    if (n <= 0) {
        return false;
    }
    s->rx_len += (size_t)n;
    s->rx_buf[s->rx_len] = '\0';

    char * start = s->rx_buf;
    char * nl = NULL;
    while ((nl = strchr(start, '\n')) != NULL) {
        *nl = '\0';
        if (nl > start && *(nl - 1) == '\r') {
            *(nl - 1) = '\0';
        }
        if (*start != '\0') {
            handle_stratum_json_line(s, start);
        }
        start = nl + 1;
    }

    size_t rem = strlen(start);
    if (rem > 0u && start != s->rx_buf) {
        memmove(s->rx_buf, start, rem + 1u);
    }
    s->rx_len = rem;
    return true;
}

static void run_zcash_pool_session(zcash_session_t * s, uint16_t pool_idx)
{
    GlobalState * gs = s->gs;
    const PoolConfig * pool = &gs->SYSTEM_MODULE.pools[pool_idx];

    s->pool_idx = pool_idx;
    s->transport = NULL;
    s->subscribed = false;
    s->authorized = false;
    s->has_target = false;
    s->has_job = false;
    s->next_msg_id = 1u;
    s->subscribe_id = 0u;
    s->authorize_id = 0u;
    s->suggest_id = 0u;
    s->last_submit_id = 0u;
    s->nonce1_len = 0u;
    s->nonce2_len = 0u;
    s->rx_len = 0u;
    zcash_clear_job_ring(s);
    s->current_job_received_us = 0;
    s->current_job_dispatched = false;
    pthread_mutex_lock(&s_hashrate_lock);
    zcash_hashrate_clear_pending(s_hashrate);
    pthread_mutex_unlock(&s_hashrate_lock);

    stratum_connection_info_t addr;
    bool ipv6_preferred = false;
    if (stratum_socket_resolve_preferred(pool->url, pool->port, true, &addr, &ipv6_preferred) != ESP_OK) {
        POOL_set_error(gs, pool_idx, "DNS resolution failed");
        return;
    }

    char * cert_copy = (pool->cert != NULL) ? strdup(pool->cert) : NULL;
    s->transport = STRATUM_V1_transport_init((tls_mode)pool->tls, cert_copy);
    if (s->transport == NULL) {
        free(cert_copy);
        POOL_set_error(gs, pool_idx, "Transport init failed");
        return;
    }

    if (pool->tls != 0) {
        char tls_host[128];
        esp_transport_ssl_set_common_name(
            s->transport,
            stratum_socket_strip_brackets(pool->url, tls_host, sizeof(tls_host)));
    }

    ESP_LOGI(TAG, "Connecting to Zcash Stratum pool %s:%u (%s)",
             pool->url, (unsigned)pool->port, addr.host_ip);
    esp_err_t conn_err = stratum_socket_connect_async(
        s->transport, addr.host_ip, pool->port, TRANSPORT_TIMEOUT_MS, zcash_should_shutdown);
    if (conn_err != ESP_OK) {
        POOL_set_error(gs, pool_idx, "Pool connect failed");
        esp_transport_close(s->transport);
        esp_transport_destroy(s->transport);
        s->transport = NULL;
        free(cert_copy);
        return;
    }

    stratum_socket_set_options(s->transport);
    POOL_clear_status(gs, pool_idx);
    POOL_set_connection_info(gs, pool_idx, addr.host_ip);

    char tx_buf[512];
    s->subscribe_id = s->next_msg_id++;
    size_t sub_len = zcash_stratum_format_subscribe(
        tx_buf, sizeof(tx_buf), s->subscribe_id, "HoneyBadger-Z1/0.1", pool->url, pool->port);
    if (sub_len == 0u || !zcash_send_line(s, tx_buf, sub_len)) {
        POOL_set_error(gs, pool_idx, "Subscribe send failed");
        goto cleanup;
    }

    s->authorize_id = s->next_msg_id++;
    size_t auth_len = zcash_stratum_format_authorize(
        tx_buf, sizeof(tx_buf), s->authorize_id,
        pool->user ? pool->user : "",
        pool->pass ? pool->pass : "x");
    if (auth_len == 0u || !zcash_send_line(s, tx_buf, auth_len)) {
        POOL_set_error(gs, pool_idx, "Authorize send failed");
        goto cleanup;
    }

    /* Every new connection and reconnect requests the chip's difficulty floor.
     * This is only a suggestion: never wait for a reply or change the target here. */
    s->suggest_id = s->next_msg_id++;
    size_t suggest_len = zcash_stratum_format_suggest_difficulty(
        tx_buf, sizeof(tx_buf), s->suggest_id, ZCASH_STRATUM_CHIP_DIFFICULTY);
    if (suggest_len != 0u && zcash_send_line(s, tx_buf, suggest_len)) {
        ESP_LOGI(TAG, "Sent mining.suggest_difficulty %u", (unsigned)ZCASH_STRATUM_CHIP_DIFFICULTY);
    } else {
        ESP_LOGW(TAG, "Could not send mining.suggest_difficulty; continuing with the pool's target");
    }

    zcash_pipeline_attach(s);
    s->last_dispatch_us = esp_timer_get_time();
    s->last_tmp451_us = s->last_dispatch_us;

    BM1746_set_temperature_poller_active(true);
    while (gs->SYSTEM_MODULE.is_connected && !stratum_reconnect_requested()) {
        if (!poll_stratum_rx(s)) {
            ESP_LOGW(TAG, "Zcash Stratum connection closed");
            break;
        }

        /* UART reception and share verification run in their own tasks. */
        vTaskDelay(pdMS_TO_TICKS(20));

        int64_t now_us = esp_timer_get_time();

        if (!gs->ASIC_initalized) {
            /* Core is off or init failed: do not send work or sensor polls. */
            s->last_dispatch_us = now_us;
            s->asic_was_initialized = false;
        } else {
            if (!s->asic_was_initialized) {
                s->asic_was_initialized = true;
                s->last_dispatch_us = 0;
                s->first_job_sent = false;
                s->tmp451_step = 0;
                s->tmp451_seq_active = false;
                /* Start the first sensor sequence right away after init.
                 * BM1746_init() already clears the cache; keep any samples
                 * gathered before the pool session connected. */
                s->last_tmp451_us = now_us - ZCASH_TMP451_POLL_US;
            }
        }
        /* TMP451: one register read per loop pass, the six-register stock
         * sequence starts every 5 s. Keeps RX polling and job dispatch running
         * between sensor reads. */
        if (gs->ASIC_initalized && !BM1746_uart_is_reserved() && !s->tmp451_seq_active &&
            (now_us - s->last_tmp451_us) >=
                (BM1746_work_enabled() ? ZCASH_TMP451_POLL_US : 1000000LL)) {
            s->tmp451_seq_active = true;
            s->tmp451_step = 0;
            s->last_tmp451_us = now_us;
            s->last_tmp451_step_us = 0;
        }
        if (gs->ASIC_initalized && !BM1746_uart_is_reserved() && s->tmp451_seq_active &&
            (now_us - s->last_tmp451_step_us) >= ZCASH_TMP451_STEP_GAP_US) {
            /* Stock TMP451 sequence: config, status, remote hi/lo, local hi/lo. */
            static const uint8_t seq[] = {
                BM1746_TMP451_REG_CONFIG,
                BM1746_TMP451_REG_STATUS,
                BM1746_TMP451_REG_REMOTE_TEMP,
                BM1746_TMP451_REG_REMOTE_LO,
                BM1746_TMP451_REG_LOCAL_TEMP,
                BM1746_TMP451_REG_LOCAL_LO,
            };
            uint8_t reg = seq[s->tmp451_step % (sizeof(seq) / sizeof(seq[0]))];
            s->tmp451_step = (uint8_t)(s->tmp451_step + 1u);
            if (s->tmp451_step >= (sizeof(seq) / sizeof(seq[0]))) {
                s->tmp451_step = 0;
                s->tmp451_seq_active = false;
            }
            (void)BM1746_request_tmp451_read(reg);
            s->last_tmp451_step_us = esp_timer_get_time();
        }

        if (gs->ASIC_initalized && !BM1746_uart_is_reserved() &&
            s->has_job && s->has_target && s->subscribed && s->authorized &&
            (s->dispatch_pending || !s->first_job_sent ||
             (now_us - s->last_dispatch_us) >= ZCASH_WORK_ROLL_INTERVAL_US)) {
            (void)zcash_dispatch_current_job(s);
        }

        if ((now_us - s->last_parser_log_us) >= ZCASH_PARSER_STATS_LOG_US) {
            bm1746_parser_stats_t st;
            uint32_t dropped = 0;
            BM1746_get_parser_stats(&st, &dropped);
            ESP_LOGI(TAG, "BM1746 RX stats: short_ok=%lu short_crc_err=%lu long_ok=%lu long_crc_err=%lu incomplete=%lu tag_mismatch=%lu solutions=%lu dropped_no_cb=%lu dispatches=%lu",
                     (unsigned long)st.short_ok, (unsigned long)st.short_crc_err,
                     (unsigned long)st.long_ok, (unsigned long)st.long_crc_err,
                     (unsigned long)st.incomplete_sets, (unsigned long)st.tag_mismatches,
                     (unsigned long)st.solutions_assembled, (unsigned long)dropped,
                     (unsigned long)s->dispatch_count);
            serial_uart_stats_t uart;
            zcash_pipeline_stats_t pipe;
            BM1746_get_uart_stats(&uart);
            zcash_get_pipeline_stats(&pipe);
            ESP_LOGI(TAG, "BM1746 UART errors: fifo_overflow=%lu buffer_full=%lu uart_framing=%lu parity=%lu breaks=%lu read_errors=%lu discarded_bytes=%lu incomplete=%lu queue=%lu/%lu queue_dropped=%lu",
                     (unsigned long)uart.fifo_overflows, (unsigned long)uart.buffer_full,
                     (unsigned long)uart.frame_errors, (unsigned long)uart.parity_errors,
                     (unsigned long)uart.breaks, (unsigned long)uart.read_errors,
                     (unsigned long)st.discarded_bytes, (unsigned long)st.incomplete_sets,
                     (unsigned long)pipe.queue_depth, (unsigned long)pipe.queue_capacity,
                     (unsigned long)pipe.queue_dropped);
            zcash_verify_stats_t vs;
            zcash_get_verify_stats(&vs);
            ESP_LOGI(TAG, "BM1746 verify diag: ok=%lu bad_fmt=%lu order=%lu dup=%lu collision=%lu | lvl1..9=%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu,%lu | canon=%lu prev=%lu sub=%lu",
                     (unsigned long)vs.ok, (unsigned long)vs.bad_format, (unsigned long)vs.order,
                     (unsigned long)vs.duplicate, (unsigned long)vs.collision,
                     (unsigned long)vs.fail_level[0], (unsigned long)vs.fail_level[1], (unsigned long)vs.fail_level[2],
                     (unsigned long)vs.fail_level[3], (unsigned long)vs.fail_level[4], (unsigned long)vs.fail_level[5],
                     (unsigned long)vs.fail_level[6], (unsigned long)vs.fail_level[7], (unsigned long)vs.fail_level[8],
                     (unsigned long)vs.order_canonicalizable, (unsigned long)vs.prev_job_match,
                     (unsigned long)vs.subnonce_match);
            ESP_LOGI(TAG, "Zcash result filter: below_target=%lu unknown_or_stale_job=%lu pool_difficulty=%.3f job_age=%lld ms",
                     (unsigned long)__atomic_load_n(&s->below_target_solutions, __ATOMIC_RELAXED),
                     (unsigned long)__atomic_load_n(&s->unknown_job_solutions, __ATOMIC_RELAXED),
                     s->has_target ? zcash_hashrate_target_difficulty(s->target_be) : 0.0,
                     (long long)(s->has_job ? (now_us - s->current_job_received_us) / 1000 : -1));
            s->last_parser_log_us = now_us;
        }

        static int64_t last_hashrate_refresh_us;
        if (now_us - last_hashrate_refresh_us >= 1000000LL) {
            last_hashrate_refresh_us = now_us;
            zcash_hashrate_refresh(gs);
        }
    }

cleanup:
    zcash_pipeline_detach();
    BM1746_set_temperature_poller_active(false);
    if (s->transport != NULL) {
        esp_transport_close(s->transport);
        esp_transport_destroy(s->transport);
        s->transport = NULL;
    }
    free(cert_copy);
}

void zcash_mining_task(void * pvParameters)
{
    GlobalState * gs = (GlobalState *)pvParameters;
    if (gs == NULL) {
        vTaskDelete(NULL);
        return;
    }

    zcash_session_t * s = (zcash_session_t *)heap_caps_calloc(1, sizeof(*s), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s == NULL) {
        s = (zcash_session_t *)calloc(1, sizeof(*s));
    }
    if (s == NULL) {
        ESP_LOGE(TAG, "Out of memory allocating Zcash mining session");
        vTaskDelete(NULL);
        return;
    }

    s->gs = gs;
    zcash_hashrate_t * history = (zcash_hashrate_t *)heap_caps_calloc(1, sizeof(*history), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (history == NULL) {
        ESP_LOGE(TAG, "Out of memory allocating Zcash hashrate history");
        free(s);
        vTaskDelete(NULL);
        return;
    }
    pthread_mutex_lock(&s_hashrate_lock);
    s_hashrate = history;
    pthread_mutex_unlock(&s_hashrate_lock);

    s->submit_buf = (char *)heap_caps_malloc(ZCASH_SUBMIT_BUF_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    s->rx_buf = (char *)heap_caps_malloc(ZCASH_RX_LINE_BUF_SIZE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s->submit_buf == NULL) {
        s->submit_buf = (char *)malloc(ZCASH_SUBMIT_BUF_SIZE);
    }
    if (s->rx_buf == NULL) {
        s->rx_buf = (char *)malloc(ZCASH_RX_LINE_BUF_SIZE);
    }
    if (s->submit_buf == NULL || s->rx_buf == NULL) {
        ESP_LOGE(TAG, "Out of memory allocating Zcash Stratum buffers");
        free(s->submit_buf);
        free(s->rx_buf);
        free(s);
        vTaskDelete(NULL);
        return;
    }

    while (!zcash_pipeline_start(s)) {
        ESP_LOGE(TAG, "Could not start BM1746 receive and share tasks; retrying");
        vTaskDelay(pdMS_TO_TICKS(ZCASH_RECONNECT_DELAY_MS));
    }

    ESP_LOGI(TAG, "Zcash Equihash (200,9) mining task started");

    for (;;) {
        if (!gs->SYSTEM_MODULE.is_connected || gs->SYSTEM_MODULE.mining_paused) {
            vTaskDelay(pdMS_TO_TICKS(500));
            continue;
        }

        uint16_t pool_idx = gs->SYSTEM_MODULE.use_fallback_stratum
            ? gs->SYSTEM_MODULE.secondary_pool_index
            : gs->SYSTEM_MODULE.primary_pool_index;

        if (!stratum_is_pool_configured(gs, pool_idx)) {
            uint16_t alt = gs->SYSTEM_MODULE.secondary_pool_index;
            if (alt != pool_idx && stratum_is_pool_configured(gs, alt)) {
                pool_idx = alt;
            } else {
                vTaskDelay(pdMS_TO_TICKS(1000));
                continue;
            }
        }

        run_zcash_pool_session(s, pool_idx);
        vTaskDelay(pdMS_TO_TICKS(ZCASH_RECONNECT_DELAY_MS));
    }
}
