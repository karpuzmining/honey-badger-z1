#ifndef Z1_TEMP_POLICY_H_
#define Z1_TEMP_POLICY_H_

#include <stdbool.h>
#include <stdint.h>

/*
 * Board 810 (Vimu Z1 Mini) thermal policy.
 *
 * Unknown readings (-1, 0, out of range, stale) are never treated as overheat.
 * After the ASIC starts, unknown ASIC temperature is tolerated for a startup
 * grace period. After that, a continuous unknown period fails safe.
 */

#define Z1_TEMP_UNKNOWN              (-1.0f)
#define Z1_TEMP_MIN_VALID_C          1.0f
#define Z1_TEMP_MAX_VALID_C          125.0f
#define Z1_TEMP_ASIC_OVERHEAT_C      75.0f
#define Z1_TEMP_VR_OVERHEAT_C        105.0f
#define Z1_TEMP_STARTUP_GRACE_MS     30000u
#define Z1_TEMP_UNKNOWN_FAILSAFE_MS  15000u
#define Z1_TEMP_SAMPLE_STALE_MS      10000u

typedef enum {
    Z1_TEMP_ACTION_NONE = 0,
    Z1_TEMP_ACTION_OVERHEAT,
    Z1_TEMP_ACTION_SENSOR_FAILSAFE,
} z1_temp_action_t;

typedef struct {
    uint32_t started_ms;
    uint32_t unknown_since_ms;
    bool unknown_active;
    bool failsafe_latched;
} z1_temp_policy_t;

bool z1_temp_is_valid(float temp_c);

/* Pick ASIC temperature: remote diode first, then local sensor, else unknown. */
float z1_temp_select_asic(float remote_c, bool remote_valid, float local_c, bool local_valid);

void z1_temp_policy_reset(z1_temp_policy_t * p, uint32_t now_ms);

z1_temp_action_t z1_temp_policy_update(z1_temp_policy_t * p,
                                      uint32_t now_ms,
                                      float asic_c,
                                      float vr_c);

#endif /* Z1_TEMP_POLICY_H_ */
