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
 *   bit 24      set when the bridge reply is valid
 *   bits 17..23 TMP451 I2C address (76)
 *   bits 8..15  echoed TMP451 register
 *   bits 0..7   data byte
 * (stock check 0x421483c0).
 */

#define BM1746_TMP451_ADDR              76u
#define BM1746_TMP451_REG_LOCAL_HI      0x00u
#define BM1746_TMP451_REG_REMOTE_HI     0x01u
#define BM1746_TMP451_REG_STATUS        0x02u
#define BM1746_TMP451_REG_CONFIG       0x03u
#define BM1746_TMP451_REG_REMOTE_LO     0x10u
#define BM1746_TMP451_REG_LOCAL_LO      0x15u
#define BM1746_TMP451_CONFIG_RANGE_BIT  0x04u
#define BM1746_TMP451_STATUS_OPEN_BIT   0x04u

/* Returns true and stores the data byte when the reply echoes dev 76 / tmp_reg. */
bool bm1746_tmp451_decode_reply(uint32_t reply, uint8_t tmp_reg, uint8_t * out_byte);

/* Stock conversion: extended range uses unsigned raw - 64, otherwise signed. */
float bm1746_tmp451_convert(uint8_t high, uint8_t low, bool extended);

#endif /* BM1746_TMP451_H_ */
