#include "z1_temp_policy.h"

#include <stddef.h>

bool z1_temp_is_valid(float temp_c)
{
    if (temp_c != temp_c) {
        return false;
    }
    return temp_c >= Z1_TEMP_MIN_VALID_C && temp_c <= Z1_TEMP_MAX_VALID_C;
}

float z1_temp_select_asic(float remote_c, bool remote_valid, float local_c, bool local_valid)
{
    if (remote_valid && z1_temp_is_valid(remote_c)) {
        return remote_c;
    }
    if (local_valid && z1_temp_is_valid(local_c)) {
        return local_c;
    }
    return Z1_TEMP_UNKNOWN;
}

void z1_temp_policy_reset(z1_temp_policy_t * p, uint32_t now_ms)
{
    if (p == NULL) {
        return;
    }
    p->started_ms = now_ms;
    p->unknown_since_ms = now_ms;
    p->unknown_active = false;
    p->failsafe_latched = false;
    p->vr_fallback_active = false;
}

z1_temp_action_t z1_temp_policy_update(z1_temp_policy_t * p,
                                      uint32_t now_ms,
                                      float asic_c,
                                      float vr_c,
                                      uint16_t core_mv,
                                      float freq_mhz)
{
    if (p == NULL) {
        return Z1_TEMP_ACTION_NONE;
    }

    bool asic_valid = z1_temp_is_valid(asic_c);
    bool vr_valid = z1_temp_is_valid(vr_c);

    if ((asic_valid && asic_c > Z1_TEMP_ASIC_OVERHEAT_C) ||
        (vr_valid && vr_c > Z1_TEMP_VR_OVERHEAT_C)) {
        p->unknown_active = false;
        p->vr_fallback_active = false;
        return Z1_TEMP_ACTION_OVERHEAT;
    }

    if (asic_valid) {
        p->unknown_active = false;
        p->vr_fallback_active = false;
        return Z1_TEMP_ACTION_NONE;
    }

    if (!p->unknown_active) {
        p->unknown_active = true;
        p->unknown_since_ms = now_ms;
    }

    uint32_t since_start = now_ms - p->started_ms;
    uint32_t unknown_for = now_ms - p->unknown_since_ms;
    if (since_start < Z1_TEMP_STARTUP_GRACE_MS) {
        return Z1_TEMP_ACTION_NONE;
    }
    if (unknown_for >= Z1_TEMP_UNKNOWN_FAILSAFE_MS) {
        bool within_stock_op = (core_mv <= Z1_TEMP_FALLBACK_MAX_MV) &&
                               (freq_mhz <= Z1_TEMP_FALLBACK_MAX_MHZ);
        if (vr_valid && within_stock_op) {
            if (vr_c > Z1_TEMP_VR_FALLBACK_OVERHEAT_C) {
                p->vr_fallback_active = false;
                return Z1_TEMP_ACTION_OVERHEAT;
            }
            p->vr_fallback_active = true;
            return Z1_TEMP_ACTION_VR_FALLBACK;
        }
        p->vr_fallback_active = false;
        if (!p->failsafe_latched) {
            p->failsafe_latched = true;
            return Z1_TEMP_ACTION_SENSOR_FAILSAFE;
        }
    }
    return Z1_TEMP_ACTION_NONE;
}
