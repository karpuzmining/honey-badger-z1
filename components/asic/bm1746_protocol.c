#include "bm1746_protocol.h"

#include <string.h>

uint8_t bm1746_crc5_bits(const uint8_t * data, uint16_t bit_len)
{
    uint8_t crc = 0x1Fu;
    uint8_t mask = 0x80u;
    size_t idx = 0;

    for (uint16_t bit_i = 0; bit_i < bit_len; bit_i++) {
        uint8_t bit = (data[idx] & mask) ? 1u : 0u;
        uint8_t top = (crc >> 4) & 1u;
        uint8_t fb = top ^ bit;

        crc = (uint8_t)(((crc << 1) | fb) ^ (fb << 2)) & 0x1Fu;

        mask >>= 1;
        if (mask == 0u) {
            mask = 0x80u;
            idx++;
        }
    }

    return crc;
}

uint16_t bm1746_crc16(const uint8_t * data, size_t len)
{
    uint16_t crc = 0xFFFFu;

    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++) {
            if (crc & 0x8000u) {
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }

    return crc;
}

void bm1746_build_short_cmd(uint8_t out[BM1746_SHORT_CMD_LEN],
                            uint8_t cmd, uint8_t chip_addr, uint8_t reg)
{
    out[0] = BM1746_HOST_PREAMBLE_0;
    out[1] = BM1746_HOST_PREAMBLE_1;
    out[2] = cmd;
    out[3] = 0x05u;
    out[4] = chip_addr;
    out[5] = reg;
    out[6] = bm1746_crc5_bits(out + 2, 32u);
}

void bm1746_build_chain_inactive(uint8_t out[BM1746_SHORT_CMD_LEN])
{
    bm1746_build_short_cmd(out, BM1746_CMD_CHAIN_INACTIVE, 0x00u, 0x00u);
}

void bm1746_build_set_address(uint8_t out[BM1746_SHORT_CMD_LEN], uint8_t chip_addr)
{
    bm1746_build_short_cmd(out, BM1746_CMD_SET_ADDR, chip_addr, 0x00u);
}

void bm1746_build_read_reg(uint8_t out[BM1746_SHORT_CMD_LEN],
                           bool broadcast, uint8_t chip_addr, uint8_t reg)
{
    uint8_t cmd = broadcast ? BM1746_CMD_READ_REG_BCAST : BM1746_CMD_READ_REG;
    bm1746_build_short_cmd(out, cmd, chip_addr, reg);
}

void bm1746_build_write_reg(uint8_t out[BM1746_WRITE_REG_LEN],
                            bool broadcast, uint8_t chip_addr, uint8_t reg, uint32_t value)
{
    out[0] = BM1746_HOST_PREAMBLE_0;
    out[1] = BM1746_HOST_PREAMBLE_1;
    out[2] = broadcast ? BM1746_CMD_WRITE_REG_BCAST : BM1746_CMD_WRITE_REG;
    out[3] = 0x09u;
    out[4] = chip_addr;
    out[5] = reg;
    out[6] = (uint8_t)((value >> 24) & 0xFFu);
    out[7] = (uint8_t)((value >> 16) & 0xFFu);
    out[8] = (uint8_t)((value >> 8) & 0xFFu);
    out[9] = (uint8_t)(value & 0xFFu);
    out[10] = bm1746_crc5_bits(out + 2, 64u);
}

void bm1746_build_work_packet(uint8_t out[BM1746_WORK_PACKET_LEN],
                              uint8_t job_id, const uint8_t header140[BM1746_WORK_HEADER_LEN])
{
    out[0] = BM1746_HOST_PREAMBLE_0;
    out[1] = BM1746_HOST_PREAMBLE_1;
    out[2] = BM1746_CMD_WORK;
    out[3] = job_id & 0x7Fu;
    memcpy(out + 4, header140, BM1746_WORK_HEADER_LEN);

    uint16_t crc = bm1746_crc16(out + 2, 2u + BM1746_WORK_HEADER_LEN);
    out[144] = (uint8_t)((crc >> 8) & 0xFFu);
    out[145] = (uint8_t)(crc & 0xFFu);
}

uint32_t bm1746_pack_i2c_misc_ctrl(uint8_t dev_addr, uint8_t reg_addr, bool is_write, uint8_t data)
{
    uint32_t val = 0x01000000u;
    val |= ((uint32_t)(dev_addr & 0x7Fu)) << 17;
    val |= ((uint32_t)reg_addr) << 8;
    if (is_write) {
        val |= 0x00010000u;
        val |= (uint32_t)data;
    }
    return val;
}

uint32_t bm1746_core_timeout_for_freq(uint16_t mhz)
{
    uint32_t eff_mhz = (mhz <= 499u) ? 500u : (uint32_t)mhz;
    uint64_t scaled = (uint64_t)eff_mhz * 84000ull;

    if (scaled > 90000499ull) {
        return 180000u;
    }
    return (uint32_t)(scaled / 500ull);
}

bool bm1746_pll_reg_for_freq(uint16_t mhz, uint32_t * out_reg)
{
    if (out_reg == NULL || mhz < BM1746_PLL_MIN_MHZ || mhz > BM1746_PLL_MAX_MHZ) {
        return false;
    }

    bool found = false;
    uint32_t best_reg = 0;
    float best_err = 1e9f;
    float best_vco_dist = 1e9f;

    /*
     * PLL equation: MHz = 25 * fbdiv / (refdiv * postdiv1 * postdiv2)
     * Register layout: (fbdiv << 16) | (refdiv << 8) | (postdiv1 << 4) | postdiv2
     * Prefer postdiv2 = 1 and VCO near 1600 MHz when multiple exact dividers exist.
     */
    for (uint32_t refdiv = 1; refdiv <= 2; refdiv++) {
        for (uint32_t postdiv1 = 1; postdiv1 <= 7; postdiv1++) {
            for (uint32_t postdiv2 = 1; postdiv2 <= postdiv1; postdiv2++) {
                uint32_t div = refdiv * postdiv1 * postdiv2;
                uint32_t fb_num = (uint32_t)mhz * div;
                uint32_t fb_lo = fb_num / BM1746_PLL_REF_MHZ;

                for (uint32_t fbdiv = fb_lo; fbdiv <= fb_lo + 1u; fbdiv++) {
                    if (fbdiv < 16u || fbdiv > 240u) {
                        continue;
                    }
                    float vco = (float)(BM1746_PLL_REF_MHZ * fbdiv) / (float)refdiv;
                    if (vco < 400.0f || vco > 4500.0f) {
                        continue;
                    }
                    float f_out = vco / (float)(postdiv1 * postdiv2);
                    float err = f_out - (float)mhz;
                    if (err < 0.0f) {
                        err = -err;
                    }
                    /* Match floor-rounded entries within 1.0 MHz */
                    if (err > 1.0f) {
                        continue;
                    }
                    float vco_dist = vco - 1600.0f;
                    if (vco_dist < 0.0f) {
                        vco_dist = -vco_dist;
                    }
                    /* Prefer smaller error, then postdiv2 == 1, then VCO closer to 1600 MHz */
                    bool better = false;
                    if (!found) {
                        better = true;
                    } else if (err + 0.001f < best_err) {
                        better = true;
                    } else if (err <= best_err + 0.001f) {
                        uint32_t best_p2 = best_reg & 0x0Fu;
                        if (postdiv2 == 1u && best_p2 != 1u) {
                            better = true;
                        } else if ((postdiv2 == 1u) == (best_p2 == 1u) && vco_dist < best_vco_dist) {
                            better = true;
                        }
                    }

                    if (better) {
                        found = true;
                        best_err = err;
                        best_vco_dist = vco_dist;
                        best_reg = (fbdiv << 16) | (refdiv << 8) | (postdiv1 << 4) | postdiv2;
                    }
                }
            }
        }
    }

    if (!found) {
        return false;
    }

    *out_reg = best_reg;
    return true;
}

float bm1746_pll_freq_from_reg(uint32_t reg)
{
    uint32_t fbdiv = (reg >> 16) & 0x0FFFu;
    uint32_t refdiv = (reg >> 8) & 0x3Fu;
    uint32_t postdiv1 = (reg >> 4) & 0x0Fu;
    uint32_t postdiv2 = reg & 0x0Fu;

    if (refdiv == 0u || postdiv1 == 0u || postdiv2 == 0u) {
        return 0.0f;
    }
    return (float)(BM1746_PLL_REF_MHZ * fbdiv) / (float)(refdiv * postdiv1 * postdiv2);
}

bool bm1746_check_short_response(const uint8_t frame[BM1746_SHORT_RESP_LEN])
{
    if (frame == NULL) {
        return false;
    }
    if (frame[0] != BM1746_CHIP_PREAMBLE_0 || frame[1] != BM1746_CHIP_PREAMBLE_1) {
        return false;
    }
    if (frame[8] > 31u) {
        return false;
    }
    uint8_t calc = bm1746_crc5_bits(frame + 2, 51u);
    return calc == (frame[8] & 0x1Fu);
}

bool bm1746_decode_short_response(const uint8_t frame[BM1746_SHORT_RESP_LEN],
                                  bm1746_short_resp_t * out)
{
    if (out == NULL || !bm1746_check_short_response(frame)) {
        return false;
    }
    out->reg = frame[2];
    out->value = ((uint32_t)frame[3] << 24)
               | ((uint32_t)frame[4] << 16)
               | ((uint32_t)frame[5] << 8)
               | ((uint32_t)frame[6]);
    out->extra = frame[7];
    out->crc5 = frame[8] & 0x1Fu;
    memcpy(out->raw, frame, BM1746_SHORT_RESP_LEN);
    return true;
}

bool bm1746_is_chip_id_response(const uint8_t frame[BM1746_SHORT_RESP_LEN])
{
    bm1746_short_resp_t resp;
    if (!bm1746_decode_short_response(frame, &resp)) {
        return false;
    }
    return resp.reg == BM1746_REG_CHIP_ID
        && ((resp.value >> 16) & 0xFFFFu) == BM1746_CHIP_ID_VALUE;
}

void bm1746_stream_parser_init(bm1746_stream_parser_t * parser)
{
    if (parser == NULL) {
        return;
    }
    memset(parser, 0, sizeof(*parser));
}

void bm1746_stream_parser_reset(bm1746_stream_parser_t * parser)
{
    if (parser == NULL) {
        return;
    }
    bm1746_parser_stats_t stats = parser->stats;
    if (parser->frag_mask != 0u) {
        stats.incomplete_sets++;
    }
    memset(parser, 0, sizeof(*parser));
    parser->stats = stats;
}

static bool handle_long_fragment(bm1746_stream_parser_t * parser,
                                 const uint8_t * record,
                                 bm1746_solution_cb_t on_solution,
                                 void * ctx)
{
    uint16_t calc_crc = bm1746_crc16(record, 89u);
    uint16_t rx_crc = ((uint16_t)record[89] << 8) | (uint16_t)record[90];

    if (calc_crc != rx_crc) {
        parser->stats.long_crc_err++;
        return false;
    }

    parser->stats.long_ok++;
    uint8_t frag_idx = record[0] & 0x0Fu;

    if (frag_idx == 0u) {
        if (parser->frag_mask != 0u) {
            parser->stats.incomplete_sets++;
        }
        parser->frag_mask = 0u;
    }

    memcpy(parser->frags[frag_idx], record, BM1746_LONG_FRAG_RECORD_LEN);
    parser->frag_mask |= (uint16_t)(1u << frag_idx);

    if (frag_idx != (BM1746_LONG_FRAG_COUNT - 1u)) {
        return true;
    }

    if (parser->frag_mask != 0xFFFFu) {
        parser->stats.incomplete_sets++;
        parser->frag_mask = 0u;
        return true;
    }

    /* Verify the 3-byte tag at record[1..3] matches across all 16 fragments */
    for (size_t i = 1; i < BM1746_LONG_FRAG_COUNT; i++) {
        if (parser->frags[i][1] != parser->frags[0][1] ||
            parser->frags[i][2] != parser->frags[0][2] ||
            parser->frags[i][3] != parser->frags[0][3]) {
            parser->stats.tag_mismatches++;
            parser->frag_mask = 0u;
            return true;
        }
    }

    bm1746_solution_t sol;
    memset(&sol, 0, sizeof(sol));

    for (size_t i = 0; i < 15u; i++) {
        memcpy(sol.solution + i * BM1746_LONG_FRAG_DATA_LEN,
               parser->frags[i] + 4,
               BM1746_LONG_FRAG_DATA_LEN);
    }
    memcpy(sol.solution + 15u * BM1746_LONG_FRAG_DATA_LEN,
           parser->frags[15] + 4,
           BM1746_LONG_FRAG_LAST_DATA_LEN);

    const uint8_t * last = parser->frags[15];
    sol.chip_addr = last[1];
    sol.job_id = last[2] & 0x7Fu;
    sol.tag2 = last[3];
    sol.meta_byte = last[76];
    memcpy(sol.subnonce4, last + 77, 4u);
    memcpy(sol.nonce4, last + 85, 4u);
    memcpy(sol.tail16, last + 73, 16u);

    parser->frag_mask = 0u;
    parser->stats.solutions_assembled++;

    if (on_solution != NULL) {
        on_solution(&sol, ctx);
    }
    return true;
}

/* Feed one byte. Returns true if a complete frame failed its CRC; in that
 * case rx_buf still contains the failed frame. */
static bool parser_feed_byte(bm1746_stream_parser_t * parser, uint8_t b,
                             bm1746_short_cb_t on_short,
                             bm1746_solution_cb_t on_solution, void * ctx)
{

    if (parser->rx_len == 0u) {
        if (b == BM1746_CHIP_PREAMBLE_0) {
            parser->rx_buf[0] = b;
            parser->rx_len = 1u;
        } else {
            parser->stats.discarded_bytes++;
        }
        return false;
    }

    if (parser->rx_len == 1u) {
        if (b == BM1746_CHIP_PREAMBLE_1) {
            parser->rx_buf[1] = b;
            parser->rx_len = 2u;
            parser->expected_len = 0u;
        } else if (b == BM1746_CHIP_PREAMBLE_0) {
            parser->stats.discarded_bytes++;
            parser->rx_buf[0] = b;
            parser->rx_len = 1u;
        } else {
            parser->stats.discarded_bytes += 2u;
            parser->rx_len = 0u;
        }
        return false;
    }

    if (parser->rx_len == 2u) {
        parser->rx_buf[2] = b;
        parser->rx_len = 3u;
        parser->expected_len = ((b & 0xF0u) == 0xE0u)
                                   ? BM1746_LONG_FRAG_FRAME_LEN
                                   : BM1746_SHORT_RESP_LEN;
        return false;
    }

    parser->rx_buf[parser->rx_len++] = b;
    if (parser->rx_len < parser->expected_len) {
        return false;
    }

    bool bad;
    if (parser->expected_len == BM1746_LONG_FRAG_FRAME_LEN) {
        bad = !handle_long_fragment(parser, parser->rx_buf + 2, on_solution, ctx);
    } else {
        bm1746_short_resp_t resp;
        bad = !bm1746_decode_short_response(parser->rx_buf, &resp);
        if (!bad) {
            parser->stats.short_ok++;
            if (on_short != NULL) {
                on_short(&resp, ctx);
            }
        } else {
            parser->stats.short_crc_err++;
        }
    }

    if (bad) {
        /* Keep the failed frame for the caller to rescan. */
        return true;
    }
    parser->rx_len = 0u;
    parser->expected_len = 0u;
    return false;
}

void bm1746_stream_parser_feed(bm1746_stream_parser_t * parser,
                               const uint8_t * data, size_t len,
                               bm1746_short_cb_t on_short,
                               bm1746_solution_cb_t on_solution,
                               void * ctx)
{
    if (parser == NULL || data == NULL || len == 0u) {
        return;
    }

    for (size_t i = 0; i < len; i++) {
        uint8_t b = data[i];
        uint8_t replay[BM1746_LONG_FRAG_FRAME_LEN];
        size_t replay_pos = 0u;
        size_t replay_len = 0u;

        for (;;) {
            if (parser_feed_byte(parser, b, on_short, on_solution, ctx)) {
                /* Bytes lost by the UART can join a partial frame to the next
                 * one. Rescan everything after the failed frame's first byte
                 * so that intact later frames are not discarded with it.
                 * Each failure removes at least one byte. */
                uint8_t next[BM1746_LONG_FRAG_FRAME_LEN];
                size_t n = parser->rx_len - 1u;
                size_t rest = replay_len - replay_pos;
                memcpy(next, parser->rx_buf + 1, n);
                if (rest > 0u) {
                    memcpy(next + n, replay + replay_pos, rest);
                    n += rest;
                }
                memcpy(replay, next, n);
                replay_pos = 0u;
                replay_len = n;
                parser->rx_len = 0u;
                parser->expected_len = 0u;
            }
            if (replay_pos >= replay_len) {
                break;
            }
            b = replay[replay_pos++];
        }
    }
}

void bm1746_apply_solution_nonce(uint8_t header140[BM1746_WORK_HEADER_LEN],
                                 const bm1746_solution_t * sol)
{
    if (header140 == NULL || sol == NULL) {
        return;
    }
    memcpy(header140 + BM1746_HEADER_NONCE_PATCH_OFF,
           sol->nonce4,
           BM1746_HEADER_NONCE_PATCH_LEN);
}
