#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "z1_ramp.h"

static void simulate(z1_ramp_t * r, uint32_t * now, uint16_t mv, uint16_t mhz)
{
    int steps = 0;
    for (int i = 0; i < 500; i++) {
        uint16_t value = 0;
        *now += 100;
        z1_ramp_action_t a = z1_ramp_next(r, *now, mv, mhz, 40.0f, 45.0f, (int16_t)r->mv, true, &value);
        if (a == Z1_RAMP_SET_VOLTAGE) {
            int d = (int)value - (int)r->mv;
            assert(d >= -20 && d <= 20 && d != 0);
            if (value > r->mv) assert(r->mhz <= mhz);
            else assert(r->mhz <= mhz);
        } else if (a == Z1_RAMP_SET_FREQUENCY) {
            int d = (int)value - (int)r->mhz;
            assert(d >= -50 && d <= 50 && d != 0);
            if (value > r->mhz) assert(r->mv == mv);
        }
        if (a != Z1_RAMP_HOLD) {
            z1_ramp_commit(r, a, value, *now);
            steps++;
        }
        if (r->work_enabled && r->mv == mv && r->mhz == mhz) {
            assert(steps > 0 || (mv == 700 && mhz == 400));
            return;
        }
    }
    assert(!"ramp did not complete");
}

int main(void)
{
    z1_ramp_t r;
    uint32_t now = 0;
    uint16_t v = 0;
    z1_ramp_reset(&r, Z1_RAMP_START_MV, z1_ramp_start_freq(850), now);
    assert(r.mv == 700 && r.mhz == 400);
    assert(z1_ramp_start_freq(300) == 300);

    const float bad[] = {-1.0f, 0.0f, NAN, 76.0f, 130.0f};
    for (unsigned j = 0; j < sizeof(bad) / sizeof(bad[0]); j++) {
        for (int i = 0; i < 20; i++) {
            now += 500;
            assert(z1_ramp_next(&r, now, 880, 850, bad[j], 45.0f, 700, true, &v) == Z1_RAMP_HOLD);
            assert(!r.work_enabled);
        }
    }

    /* Regulator mismatch or fault also holds the ramp. */
    now += 500;
    assert(z1_ramp_next(&r, now, 880, 850, 35.0f, 45.0f, 650, true, &v) == Z1_RAMP_HOLD);
    assert(z1_ramp_next(&r, now, 880, 850, 35.0f, -73.0f, 700, true, &v) == Z1_RAMP_HOLD);
    assert(z1_ramp_next(&r, now, 880, 850, 35.0f, 45.0f, 700, false, &v) == Z1_RAMP_HOLD);

    assert(z1_ramp_next(&r, now, 880, 850, 35.0f, 45.0f, 700, true, &v) == Z1_RAMP_SET_VOLTAGE);
    assert(v == 720 && r.mv == 700); /* Not committed until the write succeeds. */
    z1_ramp_commit(&r, Z1_RAMP_SET_VOLTAGE, v, now);
    assert(z1_ramp_next(&r, now + 100, 880, 850, 35.0f, 45.0f, 720, true, &v) == Z1_RAMP_HOLD);
    assert(!r.work_enabled);

    simulate(&r, &now, 880, 850);
    assert(r.mv == 880 && r.mhz == 850 && r.work_enabled);

    /* Lower the frequency before lowering voltage. */
    now += 500;
    assert(z1_ramp_next(&r, now, 700, 700, 40.0f, 45.0f, 880, true, &v) == Z1_RAMP_SET_FREQUENCY);
    assert(v == 800);
    simulate(&r, &now, 700, 700);

    simulate(&r, &now, 875, 825);
    assert(r.mv == 875 && r.mhz == 825);

    /* Losing the ASIC sensor stops new work; reductions remain possible. */
    assert(z1_ramp_next(&r, now, 880, 850, -1.0f, 45.0f, 875, true, &v) == Z1_RAMP_HOLD);
    assert(!r.work_enabled);

    /* Timer wraparound. */
    now = UINT32_MAX - 1000u;
    z1_ramp_reset(&r, 700, 400, now);
    simulate(&r, &now, 880, 850);

    assert(z1_ramp_regulator_anomaly(-1, -73.0f, 880));
    assert(z1_ramp_regulator_anomaly(0, 64.0f, 880));
    assert(z1_ramp_regulator_anomaly(880, NAN, 880));
    assert(z1_ramp_regulator_anomaly(800, 64.0f, 880));
    assert(!z1_ramp_regulator_anomaly(883, 64.0f, 880));
    puts("PASS: Z1 ramp and regulator anomaly tests");
    return 0;
}
