#ifndef BM1746_TMP451_H_
#define BM1746_TMP451_H_

#include <stdbool.h>
#include <stdint.h>

/*
 * TMP451 behind the BM1746 register 0x20 I2C bridge (Vimu Z1 Mini).
 *
 * Stock init writes TMP451 configuration (write register 0x09) = 0x04, which
 * sets the RANGE bit, so temperatures are in extended range (raw - 64).
 * Stock reads configuration register 0x03 and uses bit 2 as the extended flag
 * (0x4202ba90..0x4202ba9e), then converts high/low bytes at 0x4207ac68.
 *
 * A register 0x20 read reply packs:
 *   bit 31      I2C bridge BUSY flag (1 while transaction is still in flight;
 *               data byte still holds the previous completed read!)
 *   bit 24      set when the bridge reply is valid
 *   bits 17..23 TMP451 I2C address (76)
 *   bits 8..15  echoed TMP451 register
 *   bits 0..7   data byte
 * (stock check 0x421483c0). Stock also stores a register 0x20 reply only when
 * the response extra byte (frame byte 7) is 0 (0x420799e5).
 */

#define BM1746_TMP451_ADDR              76u
#define BM1746_TMP451_REG_LOCAL_HI      0x00u
#define BM1746_TMP451_REG_REMOTE_HI     0x01u
#define BM1746_TMP451_REG_STATUS        0x02u
#define BM1746_TMP451_REG_CONFIG        0x03u
#define BM1746_TMP451_REG_REMOTE_LO     0x10u
#define BM1746_TMP451_REG_LOCAL_LO      0x15u
#define BM1746_TMP451_CONFIG_RANGE_BIT  0x04u
#define BM1746_TMP451_STATUS_OPEN_BIT   0x04u
#define BM1746_TMP451_BRIDGE_BUSY_BIT   0x80000000u

typedef enum {
    BM1746_TMP451_REPLY_OK = 0,
    BM1746_TMP451_REPLY_BUSY,          /* bit 31 set: I2C transaction still in progress */
    BM1746_TMP451_REPLY_NOT_VALID,     /* bit 24 clear */
    BM1746_TMP451_REPLY_WRONG_ADDR,    /* bits 17..23 != 76 */
    BM1746_TMP451_REPLY_ECHO_MISMATCH, /* bits 8..15 != requested TMP451 register */
    BM1746_TMP451_REPLY_EXTRA_NONZERO, /* response extra byte != 0 */
} bm1746_tmp451_reply_status_t;

/* Checks BUSY clear, valid bit, address 76, echoed register, extra byte 0. */
bm1746_tmp451_reply_status_t bm1746_tmp451_check_reply(uint32_t reply, uint8_t extra,
                                                      uint8_t tmp_reg, uint8_t * out_byte);

const char * bm1746_tmp451_reply_status_str(bm1746_tmp451_reply_status_t status);

/* Returns true and stores the data byte when the reply is completed and echoes dev 76 / tmp_reg. */
bool bm1746_tmp451_decode_reply(uint32_t reply, uint8_t tmp_reg, uint8_t * out_byte);

/* Stock conversion: extended range uses unsigned raw - 64, otherwise signed. */
float bm1746_tmp451_convert(uint8_t high, uint8_t low, bool extended);

/*
 * Bootstrap-safe plausibility filter for one temperature channel.
 *
 * Samples outside [1 C, 110 C] are always rejected and never become baseline.
 * With no baseline, accept the first plausible sample that agrees within 3 C
 * with another plausible sample in the recent bootstrap window (15 s).
 * With a baseline, accept when it agrees with the previous plausible sample
 * within 3 C, or moved less than 10 C/s since the last accepted sample.
 */
#define BM1746_TMP451_MIN_PLAUSIBLE_C    1.0f
#define BM1746_TMP451_MAX_PLAUSIBLE_C    110.0f
#define BM1746_TMP451_AGREE_C            3.0f
#define BM1746_TMP451_MAX_RATE_C_PER_S   10.0f
#define BM1746_TMP451_BOOT_WINDOW_SIZE   4u
#define BM1746_TMP451_BOOT_WINDOW_US     15000000LL

typedef struct {
    bool have_prev;
    float prev_c;
    bool have_accepted;
    float accepted_c;
    int64_t accepted_us;
    float boot_samples[BM1746_TMP451_BOOT_WINDOW_SIZE];
    int64_t boot_us[BM1746_TMP451_BOOT_WINDOW_SIZE];
    uint8_t boot_count;
    uint8_t boot_next;
} bm1746_tmp451_filter_t;

void bm1746_tmp451_filter_reset(bm1746_tmp451_filter_t * f);

/* Returns true and stores the accepted temperature, or false when the sample is implausible. */
bool bm1746_tmp451_filter_sample(bm1746_tmp451_filter_t * f, float sample_c, int64_t now_us,
                                 float * out_c);

#endif /* BM1746_TMP451_H_ */
