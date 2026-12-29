#ifndef Z1_POWER_SEQ_H_
#define Z1_POWER_SEQ_H_

#include <stdbool.h>
#include <stdint.h>

/*
 * Stock Vimu Z1 Mini core power-up and reset sequencing constants.
 * Recovered from Z1MINI constructor (0x4201700c), initBoard (0x42017164),
 * and initAsics (0x42016c10) with CONFIG_FREERTOS_HZ=1000 (1 ms/tick).
 */
#define Z1_POWER_MIN_MV                  700u
#define Z1_POWER_MAX_MV                  1200u
#define Z1_POWER_DEFAULT_MV              880u

#define Z1_POWER_PRE_ENABLE_DELAY1_MS    25u
#define Z1_POWER_PRE_ENABLE_DELAY2_MS    5u
#define Z1_POWER_POST_ENABLE_DELAY_MS    5u
#define Z1_POWER_VOUT_POLL_DELAY_MS      5u
#define Z1_POWER_VOUT_MAX_POLLS          40u
#define Z1_POWER_VOUT_CONFIRM_SAMPLES    3u
#define Z1_POWER_VOUT_TOLERANCE_MV       30
#define Z1_POWER_POST_RESET_RELEASE_MS   310u

typedef enum {
    Z1_POWER_SEQ_OK = 0,
    Z1_POWER_SEQ_DISABLED,
    Z1_POWER_SEQ_ERR_ARGS,
    Z1_POWER_SEQ_ERR_GPIO,
    Z1_POWER_SEQ_ERR_REGULATOR,
    Z1_POWER_SEQ_ERR_VOUT_WRITE,
    Z1_POWER_SEQ_ERR_VOUT_TIMEOUT,
} z1_power_seq_result_t;

typedef struct {
    /* Active-low GPIO 10: enable=true drives LOW (buck on), enable=false drives HIGH (buck off). */
    bool (*set_buck_enable)(bool enable, void * ctx);
    /* Active-low GPIO 1: release_high=false drives LOW (reset asserted), true drives HIGH (released). */
    bool (*set_asic_reset)(bool release_high, void * ctx);
    /* Ensure ISL68127 is initialized, PAGE 0 is selected, and PMBus CLEAR_FAULTS (0x03) is sent. */
    bool (*prepare_regulator)(void * ctx);
    /* Write ISL68127 VOUT_COMMAND (0x21) in millivolts. */
    bool (*write_vout_mv)(uint16_t mv, void * ctx);
    /* Read ISL68127 READ_VOUT (0x8B) as signed millivolts. */
    int16_t (*read_vout_mv)(void * ctx);
    /* Blocking delay in milliseconds. */
    void (*delay_ms)(uint32_t ms, void * ctx);
} z1_power_ops_t;

/* Resolve requested voltage against [700, 1200] mV, falling back to the observed stock operating point, 880 mV. */
uint16_t z1_power_resolve_target_mv(uint16_t requested_mv);

/* True when measured_mv > 0 and |measured_mv - target_mv| <= 30 mV (stock 0x42016d26). */
bool z1_power_vout_within_tolerance(int16_t measured_mv, uint16_t target_mv);

/*
 * Run the Z1 Mini core power-up and reset release sequence.
 * When CONFIG_HONEY_BADGER_Z1_ENABLE_MINING is off, forces buck off (GPIO 10 high)
 * and reset asserted (GPIO 1 low), writes nothing to VOUT_COMMAND, and returns
 * Z1_POWER_SEQ_DISABLED.
 */
z1_power_seq_result_t z1_power_up_sequence(const z1_power_ops_t * ops,
                                           void * ctx,
                                           uint16_t requested_mv,
                                           uint16_t * out_target_mv,
                                           int16_t * out_last_vout_mv);

#endif /* Z1_POWER_SEQ_H_ */
