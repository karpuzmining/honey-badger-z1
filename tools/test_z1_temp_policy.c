#include "bm1746_tmp451.h"
#include "z1_temp_policy.h"
#include "serial_init_policy.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>

static void expect_close(const char * name, float got, float want)
{
    if (fabsf(got - want) > 0.001f) {
        fprintf(stderr, "%s: got %.4f want %.4f\n", name, got, want);
        assert(0);
    }
}

int main(void)
{
    uint8_t data = 0;

    /* Bench log values: local raw 96 and remote raw 0 in extended range. */
    expect_close("local raw 96 extended", bm1746_tmp451_convert(96, 0, true), 32.0f);
    expect_close("remote raw 0 extended", bm1746_tmp451_convert(0, 0, true), -64.0f);
    expect_close("standard signed", bm1746_tmp451_convert(0xF6, 0, false), -10.0f);
    expect_close("fraction", bm1746_tmp451_convert(96, 0x80, true), 32.5f);

    /*
     * boot-2aafd8f.log reported ASIC 96.3125 C, which is 32.3125 + 64.
     * The serial log contains TMP451 TX frames only; RX reply bytes were not captured.
     * 0.3125 C is low-byte fraction 5/16, so low byte 0x50.
     * Decode must stay extended even if a config readback lacks the RANGE bit.
     */
    expect_close("bench 96.3125 standard", bm1746_tmp451_convert(96, 0x50, false), 96.3125f);
    expect_close("bench 96.3125 extended", bm1746_tmp451_convert(96, 0x50, true), 32.3125f);
    {
        uint8_t cfg = 0;
        /* Synthetic bridge reply: valid, dev 76, TMP451 reg 0x03, data 0x00 (RANGE clear). */
        assert(bm1746_tmp451_decode_reply(0x01980300u, 0x03u, &cfg) && cfg == 0x00u);
        assert((cfg & BM1746_TMP451_CONFIG_RANGE_BIT) == 0u);
        expect_close("ignore missing range bit", bm1746_tmp451_convert(96, 0x50, true), 32.3125f);
    }

    /* Reply 0x01980160: valid, dev 76, reg 1, data 0x60. */
    assert(bm1746_tmp451_decode_reply(0x01980160u, 0x01u, &data) && data == 0x60u);
    assert(!bm1746_tmp451_decode_reply(0x01980160u, 0x00u, &data));
    assert(!bm1746_tmp451_decode_reply(0x00980160u, 0x01u, &data));
    assert(!bm1746_tmp451_decode_reply(0x019A0160u, 0x01u, &data));

    assert(!z1_temp_is_valid(-1.0f));
    assert(!z1_temp_is_valid(0.0f));
    assert(!z1_temp_is_valid(-64.0f));
    assert(!z1_temp_is_valid(126.0f));
    assert(!z1_temp_is_valid(NAN));
    assert(z1_temp_is_valid(32.0f));

    expect_close("remote preferred", z1_temp_select_asic(45.0f, true, 32.0f, true), 45.0f);
    expect_close("local fallback", z1_temp_select_asic(-64.0f, true, 32.0f, true), 32.0f);
    expect_close("both unknown", z1_temp_select_asic(-1.0f, true, 0.0f, true), -1.0f);

    z1_temp_policy_t p;
    z1_temp_policy_reset(&p, 1000u);
    /* Unknown during startup grace is not a fault and not an overheat. */
    assert(z1_temp_policy_update(&p, 1000u, -1.0f, 0.0f) == Z1_TEMP_ACTION_NONE);
    assert(z1_temp_policy_update(&p, 20000u, 0.0f, -1.0f) == Z1_TEMP_ACTION_NONE);
    /* Corrected 32 C is normal. */
    assert(z1_temp_policy_update(&p, 21000u, 32.0f, 40.0f) == Z1_TEMP_ACTION_NONE);
    /* Real overheat. */
    assert(z1_temp_policy_update(&p, 22000u, 80.0f, 40.0f) == Z1_TEMP_ACTION_OVERHEAT);
    assert(z1_temp_policy_update(&p, 23000u, 40.0f, 110.0f) == Z1_TEMP_ACTION_OVERHEAT);
    /* Unknown VR does not overheat. */
    assert(z1_temp_policy_update(&p, 24000u, 40.0f, -1.0f) == Z1_TEMP_ACTION_NONE);

    /* Persistent unknown after grace fails safe once. */
    z1_temp_policy_reset(&p, 0u);
    assert(z1_temp_policy_update(&p, 31000u, -1.0f, 40.0f) == Z1_TEMP_ACTION_NONE);
    assert(z1_temp_policy_update(&p, 45000u, -1.0f, 40.0f) == Z1_TEMP_ACTION_NONE);
    assert(z1_temp_policy_update(&p, 46000u, -1.0f, 40.0f) == Z1_TEMP_ACTION_SENSOR_FAILSAFE);
    assert(z1_temp_policy_update(&p, 60000u, -1.0f, 40.0f) == Z1_TEMP_ACTION_NONE);

    /* A valid sample resets the unknown timer. */
    z1_temp_policy_reset(&p, 0u);
    assert(z1_temp_policy_update(&p, 31000u, -1.0f, 40.0f) == Z1_TEMP_ACTION_NONE);
    assert(z1_temp_policy_update(&p, 40000u, 35.0f, 40.0f) == Z1_TEMP_ACTION_NONE);
    assert(z1_temp_policy_update(&p, 41000u, -1.0f, 40.0f) == Z1_TEMP_ACTION_NONE);
    assert(z1_temp_policy_update(&p, 55000u, -1.0f, 40.0f) == Z1_TEMP_ACTION_NONE);
    assert(z1_temp_policy_update(&p, 56000u, -1.0f, 40.0f) == Z1_TEMP_ACTION_SENSOR_FAILSAFE);

    assert(serial_uart_init_action(false) == SERIAL_UART_INSTALL);
    assert(serial_uart_init_action(true) == SERIAL_UART_REUSE_RESET_BAUD);

    printf("z1 temp policy and uart init tests passed\n");
    return 0;
}
