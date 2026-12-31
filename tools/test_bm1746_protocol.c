#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bm1746_protocol.h"
#include "crc.h"

static int failures = 0;

static void expect_true(const char * name, bool cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static void expect_u32(const char * name, uint32_t actual, uint32_t expected)
{
    if (actual != expected) {
        fprintf(stderr, "FAIL: %s (got 0x%08X, expected 0x%08X)\n", name, actual, expected);
        failures++;
    }
}

typedef struct {
    int short_count;
    bm1746_short_resp_t last_short;
    int sol_count;
    bm1746_solution_t last_sol;
} test_cb_ctx_t;

static void on_short_cb(const bm1746_short_resp_t * resp, void * ctx)
{
    test_cb_ctx_t * c = (test_cb_ctx_t *)ctx;
    c->short_count++;
    c->last_short = *resp;
}

static void on_sol_cb(const bm1746_solution_t * sol, void * ctx)
{
    test_cb_ctx_t * c = (test_cb_ctx_t *)ctx;
    c->sol_count++;
    c->last_sol = *sol;
}

static void make_short_response(uint8_t out[9], uint8_t reg, uint32_t val, uint8_t extra)
{
    out[0] = 0xAAu;
    out[1] = 0x55u;
    out[2] = reg;
    out[3] = (uint8_t)((val >> 24) & 0xFFu);
    out[4] = (uint8_t)((val >> 16) & 0xFFu);
    out[5] = (uint8_t)((val >> 8) & 0xFFu);
    out[6] = (uint8_t)(val & 0xFFu);
    out[7] = extra;
    out[8] = 0x00u;
    out[8] = bm1746_crc5_bits(out + 2, 51u);
}

static void make_solution_stream(uint8_t stream[16 * 93],
                                 uint8_t chip_addr,
                                 uint8_t job_id,
                                 uint8_t tag2,
                                 const uint8_t sol1344[1344],
                                 const uint8_t tail16[16])
{
    for (size_t i = 0; i < 16u; i++) {
        uint8_t * frame = stream + i * 93u;
        uint8_t * rec = frame + 2;
        frame[0] = 0xAAu;
        frame[1] = 0x55u;
        rec[0] = (uint8_t)(0xE0u | (i & 0x0Fu));
        rec[1] = chip_addr;
        rec[2] = job_id;
        rec[3] = tag2;
        if (i < 15u) {
            memcpy(rec + 4, sol1344 + i * 85u, 85u);
        } else {
            memcpy(rec + 4, sol1344 + 15u * 85u, 69u);
            memcpy(rec + 73, tail16, 16u);
        }
        uint16_t crc = bm1746_crc16(rec, 89u);
        rec[89] = (uint8_t)((crc >> 8) & 0xFFu);
        rec[90] = (uint8_t)(crc & 0xFFu);
    }
}


static void test_recover_after_lost_bytes(void)
{
    static bm1746_stream_parser_t p;
    static test_cb_ctx_t c;
    static uint8_t broken[93];
    static uint8_t good[16 * 93];
    static uint8_t stream[93 + 16 * 93 + 9];
    uint8_t solution[1344];
    uint8_t tail[16];
    for (size_t i = 0; i < sizeof(solution); i++) solution[i] = (uint8_t)(i * 7u + 3u);
    for (size_t i = 0; i < sizeof(tail); i++) tail[i] = (uint8_t)(0x10u + i);
    make_solution_stream(good, 0, 9, 2, solution, tail);

    /* Remove bytes from the end of a fragment, as a hardware FIFO overflow
     * does. Subsequent intact fragments must all be recovered. */
    for (size_t keep = 1; keep < 93u; keep++) {
        bm1746_stream_parser_init(&p);
        memset(&c, 0, sizeof(c));
        memcpy(stream, good, keep);
        memcpy(stream + keep, good, sizeof(good));
        size_t n = keep + sizeof(good);
        size_t chunk = 1u + (keep % 31u);
        for (size_t off = 0; off < n; off += chunk) {
            size_t take = n - off < chunk ? n - off : chunk;
            bm1746_stream_parser_feed(&p, stream + off, take, on_short_cb, on_sol_cb, &c);
        }
        if (c.sol_count != 1 || p.stats.long_ok != 16u) {
            fprintf(stderr, "truncation keep=%u: solutions=%d long_ok=%u crc=%u\n",
                    (unsigned)keep, c.sol_count, (unsigned)p.stats.long_ok,
                    (unsigned)(p.stats.long_crc_err + p.stats.short_crc_err));
            failures++;
        }
        expect_true("recovered solution content", memcmp(c.last_sol.solution, solution, sizeof(solution)) == 0);
    }

    /* A damaged first fragment can make the parser treat the following data
     * as a short response. The short sensor reply after it must survive. */
    {
        uint8_t reply[9];
        make_short_response(reply, BM1746_REG_I2C_CTRL, 0x01980160u, 0);
        bm1746_stream_parser_init(&p);
        memset(&c, 0, sizeof(c));
        const uint8_t prefix[] = {0xAAu, 0x55u, 0x20u};
        memcpy(stream, prefix, sizeof(prefix));
        memcpy(stream + sizeof(prefix), reply, sizeof(reply));
        memcpy(stream + sizeof(prefix) + sizeof(reply), good, sizeof(good));
        size_t n = sizeof(prefix) + sizeof(reply) + sizeof(good);
        bm1746_stream_parser_feed(&p, stream, n, on_short_cb, on_sol_cb, &c);
        expect_u32("reply recovered after bad short frame", (uint32_t)c.short_count, 1u);
        expect_u32("solution recovered after bad short frame", (uint32_t)c.sol_count, 1u);
    }

    /* A valid fragment whose payload contains apparent preambles is still one
     * frame and must not be split. */
    {
        memset(solution, 0, sizeof(solution));
        for (size_t i = 0; i + 2u < sizeof(solution); i += 3u) {
            solution[i] = 0xAAu;
            solution[i + 1u] = 0x55u;
            solution[i + 2u] = 0xE0u;
        }
        make_solution_stream(good, 0, 10, 3, solution, tail);
        bm1746_stream_parser_init(&p);
        memset(&c, 0, sizeof(c));
        bm1746_stream_parser_feed(&p, good, sizeof(good), on_short_cb, on_sol_cb, &c);
        expect_u32("embedded preambles in valid payload", (uint32_t)c.sol_count, 1u);
        expect_u32("valid payload produces no CRC errors", p.stats.long_crc_err + p.stats.short_crc_err, 0u);
    }

    /* Deterministic noise plus valid data exercises repeated rescanning. */
    {
        uint32_t state = 12345u;
        bm1746_stream_parser_init(&p);
        for (size_t round = 0; round < 2000u; round++) {
            for (size_t i = 0; i < sizeof(broken); i++) {
                state = state * 1664525u + 1013904223u;
                uint8_t v = (uint8_t)(state >> 24);
                if ((v & 3u) == 0u) v = 0xAAu;
                else if ((v & 3u) == 1u) v = 0x55u;
                else if ((v & 7u) == 2u) v = 0xE0u;
                broken[i] = v;
            }
            bm1746_stream_parser_feed(&p, broken, sizeof(broken), NULL, NULL, NULL);
            expect_true("parser remains within frame buffer", p.rx_len < BM1746_LONG_FRAG_FRAME_LEN);
        }
    }
}

int main(void)
{
    /* 1. Short commands & CRC5 parity with components/asic/crc.c */
    uint8_t cmd[7];
    bm1746_build_read_reg(cmd, true, 0x00u, BM1746_REG_CHIP_ID);
    expect_u32("read_reg preamble0", cmd[0], 0x55u);
    expect_u32("read_reg preamble1", cmd[1], 0xAAu);
    expect_u32("read_reg bcast cmd", cmd[2], 0x52u);
    expect_u32("read_reg len", cmd[3], 0x05u);
    expect_u32("read_reg crc5 matches crc.c", cmd[6], crc5(cmd + 2, 4));

    bm1746_build_read_reg(cmd, false, 0x02u, BM1746_REG_PLL);
    expect_u32("read_reg addressed cmd", cmd[2], 0x42u);
    expect_u32("read_reg addr", cmd[4], 0x02u);
    expect_u32("read_reg reg", cmd[5], BM1746_REG_PLL);
    expect_u32("read_reg addressed crc5", cmd[6], crc5(cmd + 2, 4));

    bm1746_build_chain_inactive(cmd);
    expect_u32("chain_inactive cmd", cmd[2], 0x53u);
    expect_u32("chain_inactive crc5", cmd[6], crc5(cmd + 2, 4));

    bm1746_build_set_address(cmd, 0x00u);
    expect_u32("set_address cmd", cmd[2], 0x40u);

    /* 2. Register writes (11 bytes) */
    uint8_t wcmd[11];
    bm1746_build_write_reg(wcmd, true, 0x00u, BM1746_REG_CORE_TIMEOUT, 0x00014820u);
    expect_u32("write_reg bcast cmd", wcmd[2], 0x51u);
    expect_u32("write_reg len", wcmd[3], 0x09u);
    expect_u32("write_reg val[0]", wcmd[6], 0x00u);
    expect_u32("write_reg val[1]", wcmd[7], 0x01u);
    expect_u32("write_reg val[2]", wcmd[8], 0x48u);
    expect_u32("write_reg val[3]", wcmd[9], 0x20u);
    expect_u32("write_reg crc5 matches crc.c", wcmd[10], crc5(wcmd + 2, 8));

    bm1746_build_write_reg(wcmd, false, 0x00u, BM1746_REG_MISC_BAUD, BM1746_BAUD_FAST_REG);
    expect_u32("write_reg addressed cmd", wcmd[2], 0x41u);
    expect_u32("write_reg addressed crc5", wcmd[10], crc5(wcmd + 2, 8));

    /* 3. Work packet (146 bytes) & CRC16 parity with crc16_false */
    uint8_t hdr[140];
    for (size_t i = 0; i < sizeof(hdr); i++) {
        hdr[i] = (uint8_t)(i ^ 0xA5u);
    }
    uint8_t wpkt[146];
    bm1746_build_work_packet(wpkt, 0xABu, hdr);
    expect_u32("work preamble0", wpkt[0], 0x55u);
    expect_u32("work preamble1", wpkt[1], 0xAAu);
    expect_u32("work cmd", wpkt[2], 0x20u);
    expect_u32("work job_id masked 7-bit", wpkt[3], 0x2Bu);
    expect_true("work header copied", memcmp(wpkt + 4, hdr, 140) == 0);
    uint16_t expected_crc16 = crc16_false(wpkt + 2, 142);
    uint16_t actual_crc16 = (uint16_t)(((uint16_t)wpkt[144] << 8) | wpkt[145]);
    expect_u32("work crc16 matches crc16_false", actual_crc16, expected_crc16);

    /* 4. Misc-control I2C packer */
    expect_u32("pack_i2c init call (76, 9, write, 4)",
               bm1746_pack_i2c_misc_ctrl(76u, 9u, true, 4u), 0x01990904u);
    expect_u32("pack_i2c TMP451 read (76, 0xFE, read, 0)",
               bm1746_pack_i2c_misc_ctrl(76u, 0xFEu, false, 0u), 0x0198FE00u);

    /* 5. Core timeout formula */
    expect_u32("timeout 400 MHz -> 84000", bm1746_core_timeout_for_freq(400u), 84000u);
    expect_u32("timeout 500 MHz -> 84000", bm1746_core_timeout_for_freq(500u), 84000u);
    expect_u32("timeout 800 MHz -> 134400", bm1746_core_timeout_for_freq(800u), 134400u);
    expect_u32("timeout 925 MHz -> 155400", bm1746_core_timeout_for_freq(925u), 155400u);
    expect_u32("timeout 1200 MHz -> clamped 180000", bm1746_core_timeout_for_freq(1200u), 180000u);

    /* 6. PLL solver across Z1 Mini operating range */
    const uint16_t test_freqs[] = {100, 125, 400, 500, 700, 780, 800, 805, 815, 825, 850, 900, 925};
    for (size_t i = 0; i < sizeof(test_freqs) / sizeof(test_freqs[0]); i++) {
        uint32_t pll_reg = 0;
        bool ok = bm1746_pll_reg_for_freq(test_freqs[i], &pll_reg);
        expect_true("pll_reg_for_freq succeeds", ok);
        float actual_mhz = bm1746_pll_freq_from_reg(pll_reg);
        float err = fabsf(actual_mhz - (float)test_freqs[i]);
        if (err > 1.0f) {
            fprintf(stderr, "FAIL: PLL %u MHz -> reg 0x%08X (%.2f MHz)\n",
                    test_freqs[i], pll_reg, actual_mhz);
            failures++;
        }
    }
    uint32_t bad_reg = 0;
    expect_true("pll rejects 99 MHz", !bm1746_pll_reg_for_freq(99u, &bad_reg));
    expect_true("pll rejects 926 MHz", !bm1746_pll_reg_for_freq(926u, &bad_reg));

    /* 7. Short response validation & chip ID detection */
    uint8_t sresp[9];
    make_short_response(sresp, BM1746_REG_CHIP_ID, 0x17460000u, 0x00u);
    expect_true("valid chip-ID response accepted", bm1746_check_short_response(sresp));
    expect_true("is_chip_id_response true", bm1746_is_chip_id_response(sresp));

    sresp[8] |= 0x20u; /* > 31 must fail */
    expect_true("short response with byte[8] > 31 rejected", !bm1746_check_short_response(sresp));

    make_short_response(sresp, BM1746_REG_PLL, 0x00800221u, 0x00u);
    expect_true("PLL response valid", bm1746_check_short_response(sresp));
    expect_true("PLL response is not chip-ID", !bm1746_is_chip_id_response(sresp));

    /* 8. Full 16-fragment 1344-byte solution reassembly (1-byte-at-a-time + garbage + interleaved short) */
    uint8_t expected_sol[1344];
    for (size_t i = 0; i < sizeof(expected_sol); i++) {
        expected_sol[i] = (uint8_t)((i * 37u + 11u) & 0xFFu);
    }
    uint8_t tail16[16];
    for (size_t i = 0; i < 16u; i++) {
        tail16[i] = (uint8_t)(0xC0u + i);
    }

    uint8_t sol_stream[16 * 93];
    make_solution_stream(sol_stream, 0x00u, 0x2Bu, 0x77u, expected_sol, tail16);

    bm1746_stream_parser_t parser;
    bm1746_stream_parser_init(&parser);
    test_cb_ctx_t ctx;
    memset(&ctx, 0, sizeof(ctx));

    /* Feed leading garbage + short response + first 8 frags + short + last 8 frags byte-by-byte */
    uint8_t garbage[] = {0x00u, 0xAAu, 0xAAu, 0x12u, 0x55u};
    bm1746_stream_parser_feed(&parser, garbage, sizeof(garbage), on_short_cb, on_sol_cb, &ctx);
    bm1746_stream_parser_feed(&parser, sresp, sizeof(sresp), on_short_cb, on_sol_cb, &ctx);
    for (size_t i = 0; i < 8u * 93u; i++) {
        bm1746_stream_parser_feed(&parser, &sol_stream[i], 1u, on_short_cb, on_sol_cb, &ctx);
    }
    bm1746_stream_parser_feed(&parser, sresp, sizeof(sresp), on_short_cb, on_sol_cb, &ctx);
    for (size_t i = 8u * 93u; i < 16u * 93u; i++) {
        bm1746_stream_parser_feed(&parser, &sol_stream[i], 1u, on_short_cb, on_sol_cb, &ctx);
    }

    expect_u32("short responses decoded", (uint32_t)ctx.short_count, 2u);
    expect_u32("solutions assembled", (uint32_t)ctx.sol_count, 1u);
    expect_u32("solution job_id", ctx.last_sol.job_id, 0x2Bu);
    expect_u32("solution chip_addr", ctx.last_sol.chip_addr, 0x00u);
    expect_u32("solution tag2", ctx.last_sol.tag2, 0x77u);
    expect_true("1344-byte solution exact match",
                memcmp(ctx.last_sol.solution, expected_sol, 1344u) == 0);
    expect_true("nonce4 matches tail16[12..15] (record15[85..88])",
                memcmp(ctx.last_sol.nonce4, tail16 + 12, 4u) == 0);
    expect_true("subnonce4 matches tail16[4..7] (record15[77..80])",
                memcmp(ctx.last_sol.subnonce4, tail16 + 4, 4u) == 0);
    expect_true("tail16 exact match", memcmp(ctx.last_sol.tail16, tail16, 16u) == 0);

    /* Patch header[136..139] with nonce4 */
    bm1746_apply_solution_nonce(hdr, &ctx.last_sol);
    expect_true("header[136..139] patched with nonce4",
                memcmp(hdr + 136, tail16 + 12, 4u) == 0);

    /* 9. Error cases: bad CRC16, tag mismatch, incomplete set */
    uint8_t bad_crc_stream[16 * 93];
    memcpy(bad_crc_stream, sol_stream, sizeof(sol_stream));
    bad_crc_stream[3 * 93 + 10] ^= 0x01u; /* corrupt frag 3 */
    bm1746_stream_parser_feed(&parser, bad_crc_stream, sizeof(bad_crc_stream), on_short_cb, on_sol_cb, &ctx);
    expect_u32("bad CRC16 does not assemble solution", (uint32_t)ctx.sol_count, 1u);
    expect_u32("long_crc_err incremented", parser.stats.long_crc_err, 1u);
    expect_u32("incomplete_sets incremented", parser.stats.incomplete_sets, 1u);

    uint8_t bad_tag_stream[16 * 93];
    memcpy(bad_tag_stream, sol_stream, sizeof(sol_stream));
    bad_tag_stream[5 * 93 + 4] ^= 0x01u; /* flip job_id tag byte in frag 5, recompute CRC16 */
    uint16_t recomputed = bm1746_crc16(bad_tag_stream + 5 * 93 + 2, 89u);
    bad_tag_stream[5 * 93 + 91] = (uint8_t)((recomputed >> 8) & 0xFFu);
    bad_tag_stream[5 * 93 + 92] = (uint8_t)(recomputed & 0xFFu);
    bm1746_stream_parser_feed(&parser, bad_tag_stream, sizeof(bad_tag_stream), on_short_cb, on_sol_cb, &ctx);
    expect_u32("tag mismatch does not assemble solution", (uint32_t)ctx.sol_count, 1u);
    expect_u32("tag_mismatches incremented", parser.stats.tag_mismatches, 1u);

    /* 11. Solution fragments split across sensor-read drain chunks, with TMP451
     * register 0x20 replies between fragments and inside chunk boundaries.
     * Every fragment must still reach the reassembler. */
    {
        bm1746_stream_parser_t p2;
        bm1746_stream_parser_init(&p2);
        test_cb_ctx_t c2;
        memset(&c2, 0, sizeof(c2));
        uint8_t tmp_reply[9];
        make_short_response(tmp_reply, BM1746_REG_I2C_CTRL, 0x01980160u, 0x00u);

        uint8_t mixed[16 * 93 + 17 * 9];
        size_t mlen = 0;
        for (size_t f = 0; f < 16u; f++) {
            memcpy(mixed + mlen, tmp_reply, sizeof(tmp_reply));
            mlen += sizeof(tmp_reply);
            memcpy(mixed + mlen, sol_stream + f * 93u, 93u);
            mlen += 93u;
        }
        memcpy(mixed + mlen, tmp_reply, sizeof(tmp_reply));
        mlen += sizeof(tmp_reply);

        /* Chunk sizes mimic partial UART reads during a sensor transaction. */
        const size_t chunks[] = {1u, 7u, 40u, 3u, 93u, 5u, 128u, 11u, 256u, 2u};
        size_t off = 0;
        size_t ci = 0;
        while (off < mlen) {
            size_t n = chunks[ci % (sizeof(chunks) / sizeof(chunks[0]))];
            if (n > mlen - off) {
                n = mlen - off;
            }
            bm1746_stream_parser_feed(&p2, mixed + off, n, on_short_cb, on_sol_cb, &c2);
            off += n;
            ci++;
        }
        expect_u32("sensor-interleaved TMP451 replies decoded", (uint32_t)c2.short_count, 17u);
        expect_u32("solution assembled across sensor-read chunks", (uint32_t)c2.sol_count, 1u);
        expect_true("sensor-interleaved solution exact match",
                    memcmp(c2.last_sol.solution, expected_sol, sizeof(expected_sol)) == 0);
        expect_u32("sensor-interleaved job_id", c2.last_sol.job_id, 0x2Bu);
        expect_u32("no incomplete sets", p2.stats.incomplete_sets, 0u);
        expect_u32("no long CRC errors", p2.stats.long_crc_err, 0u);
    }

    {
        static bm1746_stream_parser_t diag;
        const uint8_t noise[] = {0x00u, 0x11u, 0xAAu, 0x22u, 0xAAu, 0xAAu, 0x55u, 0x01u};
        bm1746_stream_parser_init(&diag);
        bm1746_stream_parser_feed(&diag, noise, sizeof(noise), NULL, NULL, NULL);
        expect_u32("count bytes discarded while resynchronizing", diag.stats.discarded_bytes, 5u);
        diag.frag_mask = 0x0003u;
        diag.stats.long_crc_err = 2u;
        bm1746_stream_parser_reset(&diag);
        expect_u32("reset counts abandoned incomplete solution", diag.stats.incomplete_sets, 1u);
        expect_u32("reset preserves discarded byte count", diag.stats.discarded_bytes, 5u);
        expect_u32("reset preserves CRC errors", diag.stats.long_crc_err, 2u);
        expect_u32("reset clears partial frame", (uint32_t)diag.rx_len, 0u);
        bm1746_stream_parser_reset(&diag);
        expect_u32("empty reset does not add incomplete solution", diag.stats.incomplete_sets, 1u);
    }

    test_recover_after_lost_bytes();

    if (failures != 0) {
        fprintf(stderr, "%d BM1746 protocol check(s) failed\n", failures);
        return 1;
    }

    printf("BM1746 protocol, PLL, and 1344-byte solution reassembly checks passed\n");
    return 0;
}
