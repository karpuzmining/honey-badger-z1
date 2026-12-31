#ifndef ZCASH_MINING_TASK_H_
#define ZCASH_MINING_TASK_H_

/*
 * FreeRTOS Zcash Equihash (200,9) Stratum + BM1746 mining task for Vimu Z1 Mini.
 *
 * Connects to the configured pool over the active network (Wi-Fi) using
 * ESP-Miner's stratum_socket/esp_transport stack, speaks ZIP 301 Zcash
 * Stratum (mining.subscribe, mining.authorize, mining.set_target,
 * mining.notify, mining.submit), dispatches 140-byte PoW headers to BM1746
 * via BM1746_send_zcash_header(), polls BM1746_poll_rx() for 1344-byte
 * Equihash solutions and TMP451 temperature readbacks, verifies every
 * solution with Equihash (200,9) + double-SHA256 target check before
 * submitting shares to the pool.
 */
#include "global_state.h"
#include "zcash_hashrate.h"

void zcash_mining_task(void * pvParameters);
void zcash_hashrate_refresh(GlobalState * gs);
typedef struct {
    uint32_t queue_dropped;
    uint32_t queue_depth;
    uint32_t queue_capacity;
} zcash_pipeline_stats_t;

void zcash_get_pipeline_stats(zcash_pipeline_stats_t * out);
void zcash_hashrate_get_values(zcash_hashrate_values_t * out);

#endif /* ZCASH_MINING_TASK_H_ */
