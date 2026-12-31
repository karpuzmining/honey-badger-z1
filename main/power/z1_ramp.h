#ifndef Z1_RAMP_H_
#define Z1_RAMP_H_

#include <stdbool.h>
#include <stdint.h>

/* Controlled startup added by Honey Badger. Stock documentation records the
 * initial stabilization checks but no software ramp step sizes. */
#define Z1_RAMP_START_MV          700u
#define Z1_RAMP_START_MHZ         400u
#define Z1_RAMP_VOLTAGE_STEP_MV   20u
#define Z1_RAMP_FREQ_STEP_MHZ     50u
#define Z1_RAMP_VOLTAGE_MS        300u
#define Z1_RAMP_FREQ_MS           500u
#define Z1_RAMP_SENSOR_TIMEOUT_MS 45000u

typedef enum {
    Z1_RAMP_HOLD = 0,
    Z1_RAMP_SET_VOLTAGE,
    Z1_RAMP_SET_FREQUENCY,
} z1_ramp_action_t;

typedef struct {
    uint16_t mv;
    uint16_t mhz;
    uint32_t last_step_ms;
    uint32_t interval_ms;
    uint32_t unknown_since_ms;
    bool unknown;
    bool work_enabled;
} z1_ramp_t;

static inline bool z1_ramp_temp_valid(float c)
{
    return c == c && c >= 1.0f && c <= 75.0f;
}

static inline uint16_t z1_ramp_start_freq(uint16_t target)
{
    return target < Z1_RAMP_START_MHZ ? target : Z1_RAMP_START_MHZ;
}

static inline void z1_ramp_reset(z1_ramp_t * r, uint16_t mv, uint16_t mhz, uint32_t now)
{
    r->mv = mv;
    r->mhz = mhz;
    r->last_step_ms = now;
    r->interval_ms = Z1_RAMP_VOLTAGE_MS;
    r->unknown_since_ms = now;
    r->unknown = false;
    r->work_enabled = false;
}

static inline uint16_t z1_ramp_approach(uint16_t current, uint16_t target, uint16_t step)
{
    if (current < target) {
        return (uint16_t)(target - current) <= step ? target : (uint16_t)(current + step);
    }
    return (uint16_t)(current - target) <= step ? target : (uint16_t)(current - step);
}

/* Returns at most one change. The caller commits the value only after the
 * hardware write succeeds. Lower frequency before lowering voltage; raise
 * voltage before raising frequency. */
static inline z1_ramp_action_t z1_ramp_next(z1_ramp_t * r, uint32_t now,
                                           uint16_t target_mv, uint16_t target_mhz,
                                           float asic_c, float vr_c,
                                           int16_t measured_mv, bool rail_ok,
                                           uint16_t * value)
{
    bool temp_ok = z1_ramp_temp_valid(asic_c);
    if (!temp_ok) {
        if (!r->unknown) {
            r->unknown = true;
            r->unknown_since_ms = now;
        }
    } else {
        r->unknown = false;
    }

    bool vr_ok = vr_c == vr_c && vr_c >= 1.0f && vr_c <= 105.0f;
    bool voltage_ok = measured_mv > 0 &&
                      (int)measured_mv >= (int)r->mv - 30 &&
                      (int)measured_mv <= (int)r->mv + 30;
    bool safe_to_raise = temp_ok && vr_ok && voltage_ok && rail_ok;

    if (!safe_to_raise) {
        /* A transient voltage step or read error also blocks new work. */
        r->work_enabled = false;
    }

    if ((uint32_t)(now - r->last_step_ms) < r->interval_ms) {
        return Z1_RAMP_HOLD;
    }

    if (r->mhz > target_mhz) {
        *value = z1_ramp_approach(r->mhz, target_mhz, Z1_RAMP_FREQ_STEP_MHZ);
        return Z1_RAMP_SET_FREQUENCY;
    }
    if (r->mv > target_mv) {
        *value = z1_ramp_approach(r->mv, target_mv, Z1_RAMP_VOLTAGE_STEP_MV);
        return Z1_RAMP_SET_VOLTAGE;
    }
    if (!safe_to_raise) {
        return Z1_RAMP_HOLD;
    }
    if (r->mv < target_mv) {
        *value = z1_ramp_approach(r->mv, target_mv, Z1_RAMP_VOLTAGE_STEP_MV);
        return Z1_RAMP_SET_VOLTAGE;
    }
    if (r->mhz < target_mhz) {
        *value = z1_ramp_approach(r->mhz, target_mhz, Z1_RAMP_FREQ_STEP_MHZ);
        return Z1_RAMP_SET_FREQUENCY;
    }
    r->work_enabled = true;
    return Z1_RAMP_HOLD;
}

static inline void z1_ramp_commit(z1_ramp_t * r, z1_ramp_action_t action, uint16_t value, uint32_t now)
{
    if (action == Z1_RAMP_SET_VOLTAGE) {
        r->mv = value;
        r->interval_ms = Z1_RAMP_VOLTAGE_MS;
    } else if (action == Z1_RAMP_SET_FREQUENCY) {
        r->mhz = value;
        r->interval_ms = Z1_RAMP_FREQ_MS;
    }
    r->last_step_ms = now;
}

/* Decode of a failed ISL68127 read produces 0; -73 C was observed at the dropout. */
static inline bool z1_ramp_regulator_anomaly(int16_t core_mv, float vr_c, uint16_t commanded_mv)
{
    if (vr_c != vr_c || vr_c < 1.0f || vr_c > 105.0f || core_mv <= 0) {
        return true;
    }
    int diff = (int)core_mv - (int)commanded_mv;
    return diff < -50 || diff > 50;
}

#endif
