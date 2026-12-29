#ifndef ISL68127_DECODE_H_
#define ISL68127_DECODE_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ISL68127_DEVICE_ID 0x49D22800u
#define ISL68127_ID_PAYLOAD_LEN 4u
/* PMBus Block Read: one byte count followed by the payload. */
#define ISL68127_ID_BLOCK_LEN (1u + ISL68127_ID_PAYLOAD_LEN)

/* Decode IC_DEVICE_ID (0xAD) or IC_DEVICE_REV (0xAE). */
static inline bool isl68127_decode_id_block(const uint8_t * block, size_t len, uint32_t * out)
{
    if (block == NULL || out == NULL || len != ISL68127_ID_BLOCK_LEN ||
        block[0] != ISL68127_ID_PAYLOAD_LEN) {
        return false;
    }
    *out = ((uint32_t)block[1]) |
           ((uint32_t)block[2] << 8) |
           ((uint32_t)block[3] << 16) |
           ((uint32_t)block[4] << 24);
    return true;
}

/* READ_VOUT (0x8B) is a two-byte Direct-format word, 1 mV per LSB. */
static inline int16_t isl68127_decode_vout(const uint8_t raw[2])
{
    uint32_t value = ((uint32_t)raw[0]) | ((uint32_t)raw[1] << 8);
    if (value > 0x7FFFu) {
        return (int16_t)((int32_t)value - 65536);
    }
    return (int16_t)value;
}

/* Stock telemetry decode: sign-extend the 16-bit word (0x42144118).
 * READ_VIN (0x88) / 1000 -> V, READ_IOUT (0x8C) / 10 -> A, READ_POUT (0x96) -> W. */
static inline float isl68127_decode_vin_v(const uint8_t raw[2])
{
    return (float)isl68127_decode_vout(raw) / 1000.0f;
}

static inline float isl68127_decode_iout_a(const uint8_t raw[2])
{
    return (float)isl68127_decode_vout(raw) / 10.0f;
}

static inline float isl68127_decode_pout_w(const uint8_t raw[2])
{
    return (float)isl68127_decode_vout(raw);
}

#endif /* ISL68127_DECODE_H_ */
