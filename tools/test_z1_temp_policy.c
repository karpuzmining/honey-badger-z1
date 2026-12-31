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

static void test_reply_words_from_bench_logs(void)
{
    uint8_t data = 0;

    /*
     * Real replies logged in boot-56c2f22.log and boot-44d2d5d.log when read
     * after only 20 ms: bit 31 (0x80000000) was still set (I2C bridge BUSY),
     * so bits 7:0 still held the PREVIOUS transaction's byte (shifted by 1).
     * Every BUSY reply must be rejected with BM1746_TMP451_REPLY_BUSY.
     */
    assert(bm1746_tmp451_check_reply(0x81980300u, 0u, 0x03u, &data) == BM1746_TMP451_REPLY_BUSY);
    assert(bm1746_tmp451_check_reply(0x81980204u, 0u, 0x02u, &data) == BM1746_TMP451_REPLY_BUSY);
    assert(bm1746_tmp451_check_reply(0x81980151u, 0u, 0x01u, &data) == BM1746_TMP451_REPLY_BUSY);
    assert(bm1746_tmp451_check_reply(0x819801D1u, 0u, 0x01u, &data) == BM1746_TMP451_REPLY_BUSY);
    assert(bm1746_tmp451_check_reply(0x81981064u, 0u, 0x10u, &data) == BM1746_TMP451_REPLY_BUSY);
    assert(bm1746_tmp451_check_reply(0x81980030u, 0u, 0x00u, &data) == BM1746_TMP451_REPLY_BUSY);
    assert(bm1746_tmp451_check_reply(0x8198155Bu, 0u, 0x15u, &data) == BM1746_TMP451_REPLY_BUSY);
    assert(bm1746_tmp451_check_reply(0x819800A0u, 0u, 0x00u, &data) == BM1746_TMP451_REPLY_BUSY);
    assert(bm1746_tmp451_check_reply(0x8198155Fu, 0u, 0x15u, &data) == BM1746_TMP451_REPLY_BUSY);

    /*
     * Completed replies (bit 31 clear), including the real completed STATUS
     * reply 0x019802D1 from boot-56c2f22.log and the unshifted bench bytes:
     *   CONFIG    (0x03) = 0x04 (RANGE bit set)
     *   REMOTE_HI (0x01) = 0x64..0x69 (36..41 C extended)
     *   REMOTE_LO (0x10) = 0x30 (+0.1875 C)
     *   LOCAL_HI  (0x00) = 0x5B..0x5F (27..31 C extended)
     *   LOCAL_LO  (0x15) = 0x10 (+0.0625 C)
     */
    assert(bm1746_tmp451_check_reply(0x019802D1u, 0u, 0x02u, &data) == BM1746_TMP451_REPLY_OK && data == 0xD1u);
    assert(bm1746_tmp451_check_reply(0x01980304u, 0u, 0x03u, &data) == BM1746_TMP451_REPLY_OK && data == 0x04u);

    uint8_t r_hi = 0, r_lo = 0, l_hi = 0, l_lo = 0;
    assert(bm1746_tmp451_check_reply(0x01980164u, 0u, 0x01u, &r_hi) == BM1746_TMP451_REPLY_OK);
    assert(bm1746_tmp451_check_reply(0x01981030u, 0u, 0x10u, &r_lo) == BM1746_TMP451_REPLY_OK);
    expect_close("bench remote 36.1875C", bm1746_tmp451_convert(r_hi, r_lo, true), 36.1875f);

    assert(bm1746_tmp451_check_reply(0x01980169u, 0u, 0x01u, &r_hi) == BM1746_TMP451_REPLY_OK);
    assert(bm1746_tmp451_check_reply(0x019810A0u, 0u, 0x10u, &r_lo) == BM1746_TMP451_REPLY_OK);
    expect_close("bench remote 41.625C", bm1746_tmp451_convert(r_hi, r_lo, true), 41.625f);

    assert(bm1746_tmp451_check_reply(0x0198005Fu, 0u, 0x00u, &l_hi) == BM1746_TMP451_REPLY_OK);
    assert(bm1746_tmp451_check_reply(0x01981510u, 0u, 0x15u, &l_lo) == BM1746_TMP451_REPLY_OK);
    expect_close("bench local 31.0625C", bm1746_tmp451_convert(l_hi, l_lo, true), 31.0625f);

    /* Echo mismatch, extra nonzero, valid bit clear, wrong address. */
    assert(bm1746_tmp451_check_reply(0x01981030u, 0u, 0x01u, &data) == BM1746_TMP451_REPLY_ECHO_MISMATCH);
    assert(bm1746_tmp451_check_reply(0x01981030u, 1u, 0x10u, &data) == BM1746_TMP451_REPLY_EXTRA_NONZERO);
    assert(bm1746_tmp451_check_reply(0x00981030u, 0u, 0x10u, &data) == BM1746_TMP451_REPLY_NOT_VALID);
    assert(bm1746_tmp451_check_reply(0x019A1030u, 0u, 0x10u, &data) == BM1746_TMP451_REPLY_WRONG_ADDR);
}

static void test_filter(void)
{
    bm1746_tmp451_filter_t f;
    float out = 0.0f;
    const int64_t step = 3000000LL; /* one channel sample about every 3 s */

    /* Out-of-range garbage (>110 C or <1 C) must NEVER pass or bootstrap. */
    bm1746_tmp451_filter_reset(&f);
    assert(!bm1746_tmp451_filter_sample(&f, 145.375f, 0, &out));
    assert(!bm1746_tmp451_filter_sample(&f, 145.375f, step, &out));
    assert(!bm1746_tmp451_filter_sample(&f, -15.6875f, 2 * step, &out));
    assert(!bm1746_tmp451_filter_sample(&f, -15.6875f, 3 * step, &out));
    assert(!bm1746_tmp451_filter_sample(&f, 0.0f, 4 * step, &out));

    /* Alternating garbage in-range (e.g. 17 C / 96 C) must not bootstrap as overheat. */
    bm1746_tmp451_filter_reset(&f);
    assert(!bm1746_tmp451_filter_sample(&f, 17.0f, 0, &out));
    assert(!bm1746_tmp451_filter_sample(&f, 96.0f, step, &out));
    assert(!bm1746_tmp451_filter_sample(&f, 32.0f, 2 * step, &out));
    assert(!bm1746_tmp451_filter_sample(&f, 80.0f, 3 * step, &out));

    /* Bootstrap accepts first plausible sample agreeing within 3 C with a recent sample. */
    bm1746_tmp451_filter_reset(&f);
    assert(!bm1746_tmp451_filter_sample(&f, 36.1875f, 0, &out));
    assert(!bm1746_tmp451_filter_sample(&f, 145.375f, step, &out));       /* garbage ignored */
    assert(bm1746_tmp451_filter_sample(&f, 37.25f, 2 * step, &out));      /* agrees with 36.1875 */
    expect_close("bootstrapped remote", out, 37.25f);
    assert(!bm1746_tmp451_filter_sample(&f, 145.375f, 3 * step, &out));   /* spike rejected */
    assert(bm1746_tmp451_filter_sample(&f, 38.0f, 4 * step, &out));       /* normal accepted */

    /* A real sustained overheat (82 C, 83 C) is accepted on the second reading. */
    bm1746_tmp451_filter_reset(&f);
    assert(!bm1746_tmp451_filter_sample(&f, 40.0f, 0, &out));
    assert(bm1746_tmp451_filter_sample(&f, 40.5f, step, &out));
    assert(!bm1746_tmp451_filter_sample(&f, 82.0f, 2 * step, &out));
    assert(bm1746_tmp451_filter_sample(&f, 83.0f, 3 * step, &out));
    expect_close("sustained overheat", out, 83.0f);
    assert(bm1746_tmp451_filter_sample(&f, 84.0f, 4 * step, &out));

    /* Gradual warming under 10 C/s is accepted. */
    bm1746_tmp451_filter_reset(&f);
    assert(!bm1746_tmp451_filter_sample(&f, 30.0f, 0, &out));
    assert(bm1746_tmp451_filter_sample(&f, 30.0f, step, &out));
    assert(bm1746_tmp451_filter_sample(&f, 45.0f, 3 * step, &out));
    assert(!bm1746_tmp451_filter_sample(&f, 90.0f, 4 * step, &out));
}

int main(void)
{
    uint8_t data = 0;

    expect_close("local raw 96 extended", bm1746_tmp451_convert(96, 0, true), 32.0f);
    expect_close("remote raw 0 extended", bm1746_tmp451_convert(0, 0, true), -64.0f);
    expect_close("standard signed", bm1746_tmp451_convert(0xF6, 0, false), -10.0f);
    expect_close("fraction", bm1746_tmp451_convert(96, 0x80, true), 32.5f);
    expect_close("bench 96.3125 extended", bm1746_tmp451_convert(96, 0x50, true), 32.3125f);

    assert(bm1746_tmp451_decode_reply(0x01980160u, 0x01u, &data) && data == 0x60u);
    assert(!bm1746_tmp451_decode_reply(0x81980160u, 0x01u, &data)); /* BUSY bit 31 set */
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
    assert(z1_temp_policy_update(&p, 1000u, -1.0f, 35.0f, 700u, 700.0f) == Z1_TEMP_ACTION_NONE);
    assert(z1_temp_policy_update(&p, 20000u, 0.0f, 35.0f, 700u, 700.0f) == Z1_TEMP_ACTION_NONE);
    /* Corrected 32 C is normal. */
    assert(z1_temp_policy_update(&p, 21000u, 32.0f, 40.0f, 700u, 700.0f) == Z1_TEMP_ACTION_NONE);
    /* Real overheat. */
    assert(z1_temp_policy_update(&p, 22000u, 80.0f, 40.0f, 700u, 700.0f) == Z1_TEMP_ACTION_OVERHEAT);
    assert(z1_temp_policy_update(&p, 23000u, 40.0f, 110.0f, 700u, 700.0f) == Z1_TEMP_ACTION_OVERHEAT);

    /* Persistent unknown after grace at <= 880 mV / 850 MHz enters VR fallback with 80 C VR limit. */
    z1_temp_policy_reset(&p, 0u);
    assert(z1_temp_policy_update(&p, 31000u, -1.0f, 35.0f, 700u, 700.0f) == Z1_TEMP_ACTION_NONE);
    assert(z1_temp_policy_update(&p, 46000u, -1.0f, 35.0f, 700u, 700.0f) == Z1_TEMP_ACTION_VR_FALLBACK);
    assert(z1_temp_policy_update(&p, 50000u, -1.0f, 81.0f, 700u, 700.0f) == Z1_TEMP_ACTION_OVERHEAT);

    /* Overclocked (> 880 mV or > 850 MHz) or missing VR temp must NOT use VR fallback; fails safe. */
    z1_temp_policy_reset(&p, 0u);
    assert(z1_temp_policy_update(&p, 31000u, -1.0f, 35.0f, 900u, 850.0f) == Z1_TEMP_ACTION_NONE);
    assert(z1_temp_policy_update(&p, 46000u, -1.0f, 35.0f, 900u, 850.0f) == Z1_TEMP_ACTION_SENSOR_FAILSAFE);

    z1_temp_policy_reset(&p, 0u);
    assert(z1_temp_policy_update(&p, 31000u, -1.0f, -1.0f, 700u, 700.0f) == Z1_TEMP_ACTION_NONE);
    assert(z1_temp_policy_update(&p, 46000u, -1.0f, -1.0f, 700u, 700.0f) == Z1_TEMP_ACTION_SENSOR_FAILSAFE);

    assert(serial_uart_init_action(false) == SERIAL_UART_INSTALL);
    assert(serial_uart_init_action(true) == SERIAL_UART_REUSE_RESET_BAUD);

    test_reply_words_from_bench_logs();
    test_filter();
    printf("z1 temp policy and uart init tests passed\n");
    return 0;
}
