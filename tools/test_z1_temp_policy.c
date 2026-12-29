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

static void test_reply_words_from_boot_44d2d5d(void)
{
    uint8_t data = 0;
    /* Good replies logged in boot-44d2d5d.log: echo matches the requested register. */
    assert(bm1746_tmp451_check_reply(0x8198105Fu, 0u, 0x10u, &data) == BM1746_TMP451_REPLY_OK && data == 0x5Fu);
    assert(bm1746_tmp451_check_reply(0x8198155Au, 0u, 0x15u, &data) == BM1746_TMP451_REPLY_OK && data == 0x5Au);
    assert(bm1746_tmp451_check_reply(0x81980300u, 0u, 0x03u, &data) == BM1746_TMP451_REPLY_OK && data == 0x00u);
    assert(bm1746_tmp451_check_reply(0x819803D0u, 0u, 0x03u, &data) == BM1746_TMP451_REPLY_OK && data == 0xD0u);
    assert(bm1746_tmp451_check_reply(0x81981064u, 0u, 0x10u, &data) == BM1746_TMP451_REPLY_OK && data == 0x64u);
    assert(bm1746_tmp451_check_reply(0x8198155Cu, 0u, 0x15u, &data) == BM1746_TMP451_REPLY_OK && data == 0x5Cu);
    assert(bm1746_tmp451_check_reply(0x81980370u, 0u, 0x03u, &data) == BM1746_TMP451_REPLY_OK && data == 0x70u);

    /* A reply to the previous request must be rejected when its echo differs. */
    assert(bm1746_tmp451_check_reply(0x8198105Fu, 0u, 0x01u, &data) == BM1746_TMP451_REPLY_ECHO_MISMATCH);
    assert(bm1746_tmp451_check_reply(0x8198155Au, 0u, 0x00u, &data) == BM1746_TMP451_REPLY_ECHO_MISMATCH);
    assert(bm1746_tmp451_check_reply(0x819803D0u, 0u, 0x02u, &data) == BM1746_TMP451_REPLY_ECHO_MISMATCH);
    assert(bm1746_tmp451_check_reply(0x81981060u, 0u, 0x15u, &data) == BM1746_TMP451_REPLY_ECHO_MISMATCH);

    /* Stock stores a register 0x20 reply only when the extra byte is 0. */
    assert(bm1746_tmp451_check_reply(0x8198105Fu, 1u, 0x10u, &data) == BM1746_TMP451_REPLY_EXTRA_NONZERO);
    /* Valid bit clear (write-style word) and wrong address. */
    assert(bm1746_tmp451_check_reply(0x8098105Fu, 0u, 0x10u, &data) == BM1746_TMP451_REPLY_NOT_VALID);
    assert(bm1746_tmp451_check_reply(0x819A105Fu, 0u, 0x10u, &data) == BM1746_TMP451_REPLY_WRONG_ADDR);

    /* High-byte values seen on the bench, decoded extended. */
    expect_close("remote hi 0x51", bm1746_tmp451_convert(0x51, 0x5F, true), 17.3125f);
    expect_close("remote hi 0xD1", bm1746_tmp451_convert(0xD1, 0x60, true), 145.3750f);
    expect_close("local hi 0xD0", bm1746_tmp451_convert(0xD0, 0x5A, true), 144.3125f);
    expect_close("local hi 0x60", bm1746_tmp451_convert(0x60, 0x5C, true), 32.3125f);
    expect_close("local hi 0x90", bm1746_tmp451_convert(0x90, 0x5C, true), 80.3125f);
}

static void test_filter(void)
{
    bm1746_tmp451_filter_t f;
    float out = 0.0f;
    const int64_t step = 3000000LL; /* one channel sample about every 3 s */

    /* Remote sequence from boot-44d2d5d.log. */
    bm1746_tmp451_filter_reset(&f);
    assert(!bm1746_tmp451_filter_sample(&f, 17.3125f, 0, &out));          /* first sample unconfirmed */
    assert(bm1746_tmp451_filter_sample(&f, 17.3750f, step, &out));        /* agrees with previous */
    expect_close("remote accepted", out, 17.3750f);
    assert(!bm1746_tmp451_filter_sample(&f, 145.3750f, 2 * step, &out));  /* isolated jump */
    assert(bm1746_tmp451_filter_sample(&f, 17.3750f, 3 * step, &out));    /* back near last accepted */
    assert(!bm1746_tmp451_filter_sample(&f, 145.3750f, 4 * step, &out));
    assert(bm1746_tmp451_filter_sample(&f, 17.3750f, 5 * step, &out));

    /* Local sequence from boot-44d2d5d.log: erratic high bytes. */
    bm1746_tmp451_filter_reset(&f);
    const float local[] = {144.3125f, -47.6875f, -15.6875f, 160.3125f, 80.3125f, 16.3125f, 32.3125f, 0.3125f};
    for (int i = 0; i < 8; i++) {
        assert(!bm1746_tmp451_filter_sample(&f, local[i], (int64_t)i * step, &out));
    }

    /* A real sustained overheat is accepted on the second reading and stays accepted. */
    bm1746_tmp451_filter_reset(&f);
    assert(bm1746_tmp451_filter_sample(&f, 40.0f, 0, &out) == false);
    assert(bm1746_tmp451_filter_sample(&f, 40.5f, step, &out));
    assert(!bm1746_tmp451_filter_sample(&f, 82.0f, 2 * step, &out));
    assert(bm1746_tmp451_filter_sample(&f, 83.0f, 3 * step, &out));
    expect_close("sustained overheat", out, 83.0f);
    assert(bm1746_tmp451_filter_sample(&f, 84.0f, 4 * step, &out));

    /* Gradual warming under 10 C/s is accepted even when consecutive reads differ by more than 3 C. */
    bm1746_tmp451_filter_reset(&f);
    assert(!bm1746_tmp451_filter_sample(&f, 30.0f, 0, &out));
    assert(bm1746_tmp451_filter_sample(&f, 30.0f, step, &out));
    assert(bm1746_tmp451_filter_sample(&f, 45.0f, 3 * step, &out)); /* 15 C over 6 s = 2.5 C/s */
    assert(!bm1746_tmp451_filter_sample(&f, 90.0f, 4 * step, &out)); /* 45 C in 3 s, and not confirmed */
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

    test_reply_words_from_boot_44d2d5d();
    test_filter();
    printf("z1 temp policy and uart init tests passed\n");
    return 0;
}

