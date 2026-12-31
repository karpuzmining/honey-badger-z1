#ifndef BM1746_PROTOCOL_H_
#define BM1746_PROTOCOL_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/*
 * BM1746 UART wire protocol for Equihash 200,9 (Vimu Z1 Mini).
 *
 * Host-to-chip frames start with 0x55 0xAA.
 * Chip-to-host frames start with 0xAA 0x55.
 *
 * Short host commands (7 bytes):  55 AA <cmd> 05 <addr> <reg> <crc5>
 * Register writes     (11 bytes): 55 AA <cmd> 09 <addr> <reg> <val_be32> <crc5>
 * Work packets        (146 bytes): 55 AA 20 <job_id & 0x7F> <header140> <crc16_be>
 *
 * Short chip responses (9 bytes): AA 55 <reg> <val_be32> <extra> <crc5_lo5>
 * Long solution frags (93 bytes): AA 55 <0xE0|idx> <tag3> <data85> <crc16_be>
 *   16 fragments (idx 0..15) carry 15 * 85 + 69 = 1344 solution bytes plus
 *   16 bytes of metadata in fragment 15 (bytes 73..88 of the 91-byte record).
 */

#define BM1746_HOST_PREAMBLE_0          0x55u
#define BM1746_HOST_PREAMBLE_1          0xAAu
#define BM1746_CHIP_PREAMBLE_0          0xAAu
#define BM1746_CHIP_PREAMBLE_1          0x55u

#define BM1746_CMD_SET_ADDR             0x40u
#define BM1746_CMD_WRITE_REG            0x41u
#define BM1746_CMD_READ_REG             0x42u
#define BM1746_CMD_WRITE_REG_BCAST      0x51u
#define BM1746_CMD_READ_REG_BCAST       0x52u
#define BM1746_CMD_CHAIN_INACTIVE       0x53u
#define BM1746_CMD_WORK                 0x20u

#define BM1746_SHORT_CMD_LEN            7u
#define BM1746_WRITE_REG_LEN            11u
#define BM1746_WORK_HEADER_LEN          140u
#define BM1746_WORK_PACKET_LEN          146u
#define BM1746_SHORT_RESP_LEN           9u
#define BM1746_LONG_FRAG_RECORD_LEN     91u
#define BM1746_LONG_FRAG_FRAME_LEN      93u
#define BM1746_LONG_FRAG_COUNT          16u
#define BM1746_LONG_FRAG_DATA_LEN       85u
#define BM1746_LONG_FRAG_LAST_DATA_LEN  69u
#define BM1746_SOLUTION_LEN             1344u

#define BM1746_CHIP_ID_VALUE            0x1746u

/* Observed BM1746 registers on Z1 Mini */
#define BM1746_REG_CHIP_ID              0x00u
#define BM1746_REG_PLL                  0x0Cu
#define BM1746_REG_TICKET_MASK          0x14u
#define BM1746_REG_MISC_BAUD            0x1Cu
#define BM1746_REG_I2C_CTRL             0x20u
#define BM1746_REG_CORE_TIMEOUT         0x28u
#define BM1746_REG_HASH_COUNTING        0x40u
#define BM1746_REG_ANALOG_MUX           0x50u

/* Observed UART baud settings */
#define BM1746_BAUD_SLOW                115200
#define BM1746_BAUD_FAST                3125000
#define BM1746_BAUD_SLOW_REG            0x07003A01u
#define BM1746_BAUD_FAST_REG            0x07002001u
#define BM1746_BAUD_POST_PLL_OR_MASK    0x00004060u

/* Observed PLL bounds and reference clock */
#define BM1746_PLL_REF_MHZ              25u
#define BM1746_PLL_MIN_MHZ              100u
#define BM1746_PLL_MAX_MHZ              925u

/* Observed TMP451 sensor I2C address behind BM1746 reg 0x20 */
#define BM1746_TMP451_I2C_ADDR          76u
#define BM1746_TMP451_REG_LOCAL_TEMP    0x00u
#define BM1746_TMP451_REG_REMOTE_TEMP   0x01u
#define BM1746_TMP451_REG_MFG_ID        0xFEu
#define BM1746_TMP451_MFG_ID_EXPECTED   0x55u

/* Zcash header nonce patch offset (bytes 28..31 of the 32-byte nonce at 108..139) */
#define BM1746_HEADER_NONCE_PATCH_OFF   136u
#define BM1746_HEADER_NONCE_PATCH_LEN   4u

typedef struct {
    uint8_t reg;
    uint32_t value;
    uint8_t extra;
    uint8_t crc5;
    uint8_t raw[BM1746_SHORT_RESP_LEN];
} bm1746_short_resp_t;

typedef struct {
    uint8_t chip_addr;
    uint8_t job_id;
    uint8_t tag2;
    uint8_t meta_byte;
    uint8_t subnonce4[4];
    uint8_t nonce4[4];
    uint8_t tail16[16];
    uint8_t solution[BM1746_SOLUTION_LEN];
} bm1746_solution_t;

typedef struct {
    uint32_t short_ok;
    uint32_t short_crc_err;
    uint32_t long_ok;
    uint32_t long_crc_err;
    uint32_t incomplete_sets;
    uint32_t tag_mismatches;
    uint32_t solutions_assembled;
    uint32_t discarded_bytes;
} bm1746_parser_stats_t;

typedef void (*bm1746_short_cb_t)(const bm1746_short_resp_t * resp, void * ctx);
typedef void (*bm1746_solution_cb_t)(const bm1746_solution_t * sol, void * ctx);

typedef struct {
    uint8_t rx_buf[BM1746_LONG_FRAG_FRAME_LEN];
    size_t rx_len;
    size_t expected_len;
    uint8_t frags[BM1746_LONG_FRAG_COUNT][BM1746_LONG_FRAG_RECORD_LEN];
    uint16_t frag_mask;
    bm1746_parser_stats_t stats;
} bm1746_stream_parser_t;

/* CRC helpers */
uint8_t bm1746_crc5_bits(const uint8_t * data, uint16_t bit_len);
uint16_t bm1746_crc16(const uint8_t * data, size_t len);

/* Host-to-chip frame builders */
void bm1746_build_short_cmd(uint8_t out[BM1746_SHORT_CMD_LEN],
                            uint8_t cmd, uint8_t chip_addr, uint8_t reg);
void bm1746_build_chain_inactive(uint8_t out[BM1746_SHORT_CMD_LEN]);
void bm1746_build_set_address(uint8_t out[BM1746_SHORT_CMD_LEN], uint8_t chip_addr);
void bm1746_build_read_reg(uint8_t out[BM1746_SHORT_CMD_LEN],
                           bool broadcast, uint8_t chip_addr, uint8_t reg);
void bm1746_build_write_reg(uint8_t out[BM1746_WRITE_REG_LEN],
                            bool broadcast, uint8_t chip_addr, uint8_t reg, uint32_t value);
void bm1746_build_work_packet(uint8_t out[BM1746_WORK_PACKET_LEN],
                              uint8_t job_id, const uint8_t header140[BM1746_WORK_HEADER_LEN]);

/* Register packing, PLL, and core timeout helpers */
uint32_t bm1746_pack_i2c_misc_ctrl(uint8_t dev_addr, uint8_t reg_addr, bool is_write, uint8_t data);
uint32_t bm1746_core_timeout_for_freq(uint16_t mhz);
bool bm1746_pll_reg_for_freq(uint16_t mhz, uint32_t * out_reg);
float bm1746_pll_freq_from_reg(uint32_t reg);

/* Chip-to-host short response validation and decoding */
bool bm1746_check_short_response(const uint8_t frame[BM1746_SHORT_RESP_LEN]);
bool bm1746_decode_short_response(const uint8_t frame[BM1746_SHORT_RESP_LEN],
                                  bm1746_short_resp_t * out);
bool bm1746_is_chip_id_response(const uint8_t frame[BM1746_SHORT_RESP_LEN]);

/* Stream parser and 16-fragment 1344-byte solution reassembler */
void bm1746_stream_parser_init(bm1746_stream_parser_t * parser);
/* Reset framing state but keep cumulative diagnostics since boot. */
void bm1746_stream_parser_reset(bm1746_stream_parser_t * parser);
void bm1746_stream_parser_feed(bm1746_stream_parser_t * parser,
                               const uint8_t * data, size_t len,
                               bm1746_short_cb_t on_short,
                               bm1746_solution_cb_t on_solution,
                               void * ctx);

/* Patch header[136..139] with the chip's 4-byte returned nonce */
void bm1746_apply_solution_nonce(uint8_t header140[BM1746_WORK_HEADER_LEN],
                                 const bm1746_solution_t * sol);

#endif /* BM1746_PROTOCOL_H_ */
