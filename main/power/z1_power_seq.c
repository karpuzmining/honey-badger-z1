#include "z1_power_seq.h"

#include <stddef.h>

#if defined(__has_include)
#if __has_include("sdkconfig.h")
#include "sdkconfig.h"
#endif
#endif

uint16_t z1_power_resolve_target_mv(uint16_t requested_mv)
{
    if (requested_mv < Z1_POWER_MIN_MV || requested_mv > Z1_POWER_MAX_MV) {
        return Z1_POWER_DEFAULT_MV;
    }
    return requested_mv;
}

bool z1_power_vout_within_tolerance(int16_t measured_mv, uint16_t target_mv)
{
    if (target_mv == 0u || measured_mv <= 0) {
        return false;
    }
    int32_t target = (int32_t)target_mv;
    int32_t measured = (int32_t)measured_mv;
    return measured >= (target - Z1_POWER_VOUT_TOLERANCE_MV) &&
           measured <= (target + Z1_POWER_VOUT_TOLERANCE_MV);
}

z1_power_seq_result_t z1_power_up_sequence(const z1_power_ops_t * ops,
                                           void * ctx,
                                           uint16_t requested_mv,
                                           uint16_t * out_target_mv,
                                           int16_t * out_last_vout_mv)
{
    if (out_target_mv != NULL) {
        *out_target_mv = 0u;
    }
    if (out_last_vout_mv != NULL) {
        *out_last_vout_mv = 0;
    }
    if (ops == NULL ||
        ops->set_buck_enable == NULL ||
        ops->set_asic_reset == NULL ||
        ops->prepare_regulator == NULL ||
        ops->write_vout_mv == NULL ||
        ops->read_vout_mv == NULL ||
        ops->delay_ms == NULL) {
        return Z1_POWER_SEQ_ERR_ARGS;
    }

#ifndef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    (void)requested_mv;
    (void)ops->set_buck_enable(false, ctx);
    (void)ops->set_asic_reset(false, ctx);
    return Z1_POWER_SEQ_DISABLED;
#else
    /* 1-2. Start with buck off (GPIO 10 high) and ASIC reset asserted (GPIO 1 low). */
    if (!ops->set_buck_enable(false, ctx) || !ops->set_asic_reset(false, ctx)) {
        (void)ops->set_buck_enable(false, ctx);
        (void)ops->set_asic_reset(false, ctx);
        return Z1_POWER_SEQ_ERR_GPIO;
    }

    /* 3. Stock waits 25 ms + 5 ms before asserting active-low buck enable. */
    ops->delay_ms(Z1_POWER_PRE_ENABLE_DELAY1_MS, ctx);
    ops->delay_ms(Z1_POWER_PRE_ENABLE_DELAY2_MS, ctx);

    /* 4. Drive GPIO 10 low (buck on) and wait 5 ms. */
    if (!ops->set_buck_enable(true, ctx)) {
        (void)ops->set_buck_enable(false, ctx);
        (void)ops->set_asic_reset(false, ctx);
        return Z1_POWER_SEQ_ERR_GPIO;
    }
    ops->delay_ms(Z1_POWER_POST_ENABLE_DELAY_MS, ctx);

    /* 5. Verify ISL68127, select PAGE 0, and send PMBus CLEAR_FAULTS (0x03). */
    if (!ops->prepare_regulator(ctx)) {
        (void)ops->set_buck_enable(false, ctx);
        (void)ops->set_asic_reset(false, ctx);
        return Z1_POWER_SEQ_ERR_REGULATOR;
    }

    /* 6. Resolve target voltage in [700, 1200] mV (fallback 780 mV) and write VOUT_COMMAND. */
    uint16_t target_mv = z1_power_resolve_target_mv(requested_mv);
    if (out_target_mv != NULL) {
        *out_target_mv = target_mv;
    }
    if (!ops->write_vout_mv(target_mv, ctx)) {
        (void)ops->set_buck_enable(false, ctx);
        (void)ops->set_asic_reset(false, ctx);
        return Z1_POWER_SEQ_ERR_VOUT_WRITE;
    }

    /* 7. Poll READ_VOUT every 5 ms, up to 40 times, for 3 consecutive samples within +/-30 mV. */
    uint32_t consecutive_ok = 0u;
    int16_t last_vout_mv = 0;
    for (uint32_t poll = 0u; poll < Z1_POWER_VOUT_MAX_POLLS && consecutive_ok < Z1_POWER_VOUT_CONFIRM_SAMPLES; poll++) {
        ops->delay_ms(Z1_POWER_VOUT_POLL_DELAY_MS, ctx);
        last_vout_mv = ops->read_vout_mv(ctx);
        if (z1_power_vout_within_tolerance(last_vout_mv, target_mv)) {
            consecutive_ok++;
        } else {
            consecutive_ok = 0u;
        }
    }
    if (out_last_vout_mv != NULL) {
        *out_last_vout_mv = last_vout_mv;
    }

    if (consecutive_ok < Z1_POWER_VOUT_CONFIRM_SAMPLES) {
        (void)ops->set_buck_enable(false, ctx);
        (void)ops->set_asic_reset(false, ctx);
        return Z1_POWER_SEQ_ERR_VOUT_TIMEOUT;
    }

    /* 8. Release ASIC reset (GPIO 1 high) and wait 310 ms before BM1746 UART init. */
    if (!ops->set_asic_reset(true, ctx)) {
        (void)ops->set_buck_enable(false, ctx);
        (void)ops->set_asic_reset(false, ctx);
        return Z1_POWER_SEQ_ERR_GPIO;
    }
    ops->delay_ms(Z1_POWER_POST_RESET_RELEASE_MS, ctx);

    return Z1_POWER_SEQ_OK;
#endif
}
