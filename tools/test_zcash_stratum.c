#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bm1746_protocol.h"
#include "zcash_stratum.h"

static int failures = 0;

static void expect_true(const char * name, bool cond)
{
    if (!cond) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static void on_sol_capture(const bm1746_solution_t * sol, void * ctx)
{
    bm1746_solution_t * out = (bm1746_solution_t *)ctx;
    *out = *sol;
}

int main(void)
{
    /* 1. Extranonce layout validation */
    expect_true("n1=4, n2=28 valid", zcash_stratum_validate_extranonce(4u, 28u));
    expect_true("n1=18, n2=14 valid", zcash_stratum_validate_extranonce(18u, 14u));
    expect_true("n1=19, n2=13 rejected", !zcash_stratum_validate_extranonce(19u, 13u));
    expect_true("n1=4, n2=27 rejected", !zcash_stratum_validate_extranonce(4u, 27u));

    /* 2. Target parsing and 256-bit comparison */
    uint8_t target[32];
    const char * target_hex = "00000fff00000000000000000000000000000000000000000000000000000000";
    expect_true("parse 64-hex target", zcash_stratum_parse_target_hex(target_hex, target));
    expect_true("reject short target", !zcash_stratum_parse_target_hex("0000", target));

    uint8_t good_hash[32];
    memset(good_hash, 0, sizeof(good_hash));
    good_hash[2] = 0x0Eu;
    expect_true("hash below target accepted", zcash_stratum_hash_meets_target(good_hash, target));
    expect_true("hash equal to target accepted", zcash_stratum_hash_meets_target(target, target));

    uint8_t bad_hash[32];
    memcpy(bad_hash, target, sizeof(bad_hash));
    bad_hash[2] = 0x10u;
    expect_true("hash above target rejected", !zcash_stratum_hash_meets_target(bad_hash, target));

    /* 3. Notify parsing + 140-byte header + BM1746 work packet + solution + mining.submit */
    zcash_stratum_job_t job;
    bool parsed = zcash_stratum_parse_notify_fields(
        "job42",
        "04000000",
        "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff",
        "102030405060708090a0b0c0d0e0f000102030405060708090a0b0c0d0e0f000",
        "0000000000000000000000000000000000000000000000000000000000000000",
        "6950c000",
        "1c0ffff0",
        true,
        &job);
    expect_true("parse valid mining.notify", parsed);

    uint8_t nonce1[4] = {0xDEu, 0xADu, 0xBEu, 0xEFu};
    uint8_t nonce2[28];
    memset(nonce2, 0x11u, sizeof(nonce2));

    uint8_t header[ZCASH_POW_HEADER_LEN];
    expect_true("build 140-byte Zcash header",
                zcash_stratum_build_header(&job, nonce1, sizeof(nonce1), nonce2, sizeof(nonce2), header));
    expect_true("bits at offset 104",
                header[104] == 0x1Cu && header[105] == 0x0Fu && header[106] == 0xFFu && header[107] == 0xF0u);
    expect_true("nonce1 at offset 108", memcmp(header + 108, nonce1, 4u) == 0);

    uint8_t work_pkt[BM1746_WORK_PACKET_LEN];
    bm1746_build_work_packet(work_pkt, 7u, header);
    expect_true("work packet carries header", memcmp(work_pkt + 4, header, 140u) == 0);

    /* Simulate BM1746 returning a 16-fragment solution with 4-byte nonce 0x12345678 */
    uint8_t sim_sol[1344];
    for (size_t i = 0; i < sizeof(sim_sol); i++) {
        sim_sol[i] = (uint8_t)(i & 0xFFu);
    }
    uint8_t tail16[16];
    memset(tail16, 0, sizeof(tail16));
    tail16[12] = 0x12u;
    tail16[13] = 0x34u;
    tail16[14] = 0x56u;
    tail16[15] = 0x78u;

    uint8_t stream[16 * 93];
    for (size_t i = 0; i < 16u; i++) {
        uint8_t * f = stream + i * 93u;
        uint8_t * r = f + 2;
        f[0] = 0xAAu;
        f[1] = 0x55u;
        r[0] = (uint8_t)(0xE0u | i);
        r[1] = 0x00u;
        r[2] = 7u;
        r[3] = 0x00u;
        if (i < 15u) {
            memcpy(r + 4, sim_sol + i * 85u, 85u);
        } else {
            memcpy(r + 4, sim_sol + 15u * 85u, 69u);
            memcpy(r + 73, tail16, 16u);
        }
        uint16_t crc = bm1746_crc16(r, 89u);
        r[89] = (uint8_t)(crc >> 8);
        r[90] = (uint8_t)(crc & 0xFFu);
    }

    bm1746_stream_parser_t parser;
    bm1746_stream_parser_init(&parser);
    bm1746_solution_t decoded;
    memset(&decoded, 0, sizeof(decoded));
    bm1746_stream_parser_feed(&parser, stream, sizeof(stream), NULL, on_sol_capture, &decoded);

    expect_true("solution assembled from simulated chip stream", parser.stats.solutions_assembled == 1u);
    bm1746_apply_solution_nonce(header, &decoded);

    uint8_t final_nonce2[28];
    expect_true("extract updated nonce2",
                zcash_stratum_extract_nonce2(header, sizeof(nonce1), final_nonce2, sizeof(final_nonce2)));
    expect_true("updated nonce2 ends with chip nonce4",
                final_nonce2[24] == 0x12u && final_nonce2[25] == 0x34u
                && final_nonce2[26] == 0x56u && final_nonce2[27] == 0x78u);

    char sub_buf[256];
    expect_true("format mining.subscribe",
                zcash_stratum_format_subscribe(sub_buf, sizeof(sub_buf), 1u, "HoneyBadger-Z1", "pool.example", 3333u) > 0u);
    expect_true("subscribe contains method", strstr(sub_buf, "\"mining.subscribe\"") != NULL);

    char auth_buf[256];
    expect_true("format mining.authorize",
                zcash_stratum_format_authorize(auth_buf, sizeof(auth_buf), 2u, "worker1", "x") > 0u);
    expect_true("authorize contains method", strstr(auth_buf, "\"mining.authorize\"") != NULL);

    char submit_buf[4096];
    size_t submit_len = zcash_stratum_format_submit(
        submit_buf, sizeof(submit_buf), 3u, "worker1", job.job_id, job.ntime_hex,
        final_nonce2, sizeof(final_nonce2), decoded.solution);
    expect_true("format mining.submit succeeds", submit_len > 2700u);
    expect_true("submit starts with id 3", strstr(submit_buf, "{\"id\":3,\"method\":\"mining.submit\"") == submit_buf);
    expect_true("submit carries fd4005 solution prefix", strstr(submit_buf, "\"fd400500010203") != NULL);
    expect_true("submit carries patched nonce2 tail 12345678", strstr(submit_buf, "12345678\"") != NULL);
    expect_true("submit ends with newline", submit_buf[submit_len - 1u] == '\n');

    char suggest_buf[128];
    const char *suggest_expected = "{\"id\":3,\"method\":\"mining.suggest_difficulty\",\"params\":[8]}\n";
    size_t suggest_len = zcash_stratum_format_suggest_difficulty(
        suggest_buf, sizeof(suggest_buf), 3u, ZCASH_STRATUM_CHIP_DIFFICULTY);
    expect_true("suggest chip floor difficulty 8", strcmp(suggest_buf, suggest_expected) == 0);
    expect_true("suggest length", suggest_len == strlen(suggest_expected));
    expect_true("suggest fits exact buffer",
                zcash_stratum_format_suggest_difficulty(suggest_buf, suggest_len + 1u, 3u, 8u) == suggest_len);
    expect_true("suggest rejects small buffer",
                zcash_stratum_format_suggest_difficulty(suggest_buf, suggest_len, 3u, 8u) == 0u);
    expect_true("suggest rejects null buffer",
                zcash_stratum_format_suggest_difficulty(NULL, 10u, 3u, 8u) == 0u);
    expect_true("suggest rejects zero difficulty",
                zcash_stratum_format_suggest_difficulty(suggest_buf, sizeof(suggest_buf), 3u, 0u) == 0u);

    /* Reject unsafe JSON characters */
    expect_true("reject quote in worker",
                zcash_stratum_format_authorize(auth_buf, sizeof(auth_buf), 2u, "bad\"worker", "x") == 0u);

    if (failures != 0) {
        fprintf(stderr, "%d Zcash stratum check(s) failed\n", failures);
        return 1;
    }

    printf("Zcash Equihash Stratum and BM1746 end-to-end framing checks passed\n");
    return 0;
}
