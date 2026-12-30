#include <assert.h>
#include <stdio.h>
#include <math.h>
#include "ISL68127_decode.h"
#include "z1_power_seq.h"

int main(void)
{
    /* Hardware response: count 4, followed by the little-endian device ID. */
    const uint8_t captured[5] = {0x04, 0x00, 0x28, 0xD2, 0x49};
    uint32_t id = 0;
    assert(ISL68127_ID_BLOCK_LEN == sizeof(captured));
    assert(isl68127_decode_id_block(captured, sizeof(captured), &id));
    assert(id == 0x49D22800u && id == ISL68127_DEVICE_ID);

    for (unsigned count = 0; count <= 255; count++) {
        if (count == 4) {
            continue;
        }
        uint8_t bad[5] = {(uint8_t)count, 0x00, 0x28, 0xD2, 0x49};
        uint32_t out = 0xA5A5A5A5u;
        assert(!isl68127_decode_id_block(bad, sizeof(bad), &out));
        assert(out == 0xA5A5A5A5u);
    }

    for (size_t len = 0; len < sizeof(captured); len++) {
        assert(!isl68127_decode_id_block(captured, len, &id));
    }
    const uint8_t extra[6] = {0x04, 0x00, 0x28, 0xD2, 0x49, 0x00};
    assert(!isl68127_decode_id_block(extra, sizeof(extra), &id));
    assert(!isl68127_decode_id_block(NULL, 5, &id));
    assert(!isl68127_decode_id_block(captured, 5, NULL));

    /* The old four-byte read must not be accepted as a valid ID. */
    assert(!isl68127_decode_id_block(captured, 4, &id));

    const uint8_t high_bits[5] = {0x04, 0xFF, 0xFE, 0xFD, 0xFC};
    assert(isl68127_decode_id_block(high_bits, sizeof(high_bits), &id));
    assert(id == 0xFCFDFEFFu);

    const uint8_t other[5] = {0x04, 0x00, 0x4F, 0xD2, 0x49};
    assert(isl68127_decode_id_block(other, sizeof(other), &id));
    assert(id != ISL68127_DEVICE_ID);

    const struct {
        uint8_t raw[2];
        int16_t mv;
        bool within;
    } volts[] = {
        {{0x00, 0x00}, 0, false},
        {{0x0C, 0x03}, 780, true},
        {{0xEE, 0x02}, 750, true},
        {{0x2A, 0x03}, 810, true},
        {{0xED, 0x02}, 749, false},
        {{0x2B, 0x03}, 811, false},
        {{0x84, 0x03}, 900, false},
        {{0x03, 0x0C}, 3075, false},
        {{0xFF, 0xFF}, -1, false},
        {{0x00, 0x80}, -32768, false},
        {{0xFF, 0x7F}, 32767, false},
    };
    for (size_t i = 0; i < sizeof(volts) / sizeof(volts[0]); i++) {
        int16_t mv = isl68127_decode_vout(volts[i].raw);
        assert(mv == volts[i].mv);
        assert(z1_power_vout_within_tolerance(mv, 780) == volts[i].within);
    }

    {
        const uint8_t vin[2] = {0xE0, 0x2E};  /* 12000 mV */
        const uint8_t iout[2] = {0xFA, 0x00}; /* 250 -> 25.0 A */
        const uint8_t pout[2] = {0x2D, 0x00}; /* 45 W */
        const uint8_t neg[2] = {0xFF, 0xFF};
        assert(isl68127_decode_vin_v(vin) > 11.999f && isl68127_decode_vin_v(vin) < 12.001f);
        assert(isl68127_decode_iout_a(iout) > 24.99f && isl68127_decode_iout_a(iout) < 25.01f);
        assert(isl68127_decode_pout_w(pout) == 45.0f);
        assert(isl68127_decode_iout_a(neg) < -0.09f && isl68127_decode_iout_a(neg) > -0.11f);
    }

    {
        const struct {
            uint8_t raw[2];
            bool pin_ok, iin_ok;
            float pin, iin;
        } input[] = {
            {{0x00, 0x00}, true, true, 0.0f, 0.0f},
            {{0x01, 0x00}, true, true, 1.0f, 10.0f},
            {{0xC0, 0x00}, true, true, 192.0f, 1920.0f},
            {{0xCC, 0x00}, true, true, 204.0f, 2040.0f},
            {{0xE3, 0x06}, false, true, 0.0f, 17630.0f},
            {{0xE8, 0x03}, true, true, 1000.0f, 10000.0f},
            {{0xE9, 0x03}, false, true, 0.0f, 10010.0f},
            {{0x10, 0x27}, false, true, 0.0f, 100000.0f},
            {{0x11, 0x27}, false, false, 0.0f, 0.0f},
            {{0xFF, 0x7F}, false, false, 0.0f, 0.0f},
            {{0x00, 0x80}, false, false, 0.0f, 0.0f},
            {{0xFF, 0xFF}, false, false, 0.0f, 0.0f},
        };
        for (size_t i = 0; i < sizeof(input) / sizeof(input[0]); i++) {
            float pin = -1.0f, iin = -1.0f;
            assert(isl68127_decode_pin_w(input[i].raw, &pin) == input[i].pin_ok);
            assert(isl68127_decode_iin_ma(input[i].raw, &iin) == input[i].iin_ok);
            if (input[i].pin_ok) assert(pin == input[i].pin);
            else assert(isnan(pin));
            if (input[i].iin_ok) assert(iin == input[i].iin);
            else assert(isnan(iin));
        }

        /* Representative values at 11.576 V input and 161 W output. */
        const uint8_t pin_raw[2] = {0xCC, 0x00};
        const uint8_t iin_raw[2] = {0xE3, 0x06}; /* 1763 -> 17.63 A */
        const uint8_t vin_raw[2] = {0x38, 0x2D}; /* 11576 mV */
        float pin = 0, iin = 0;
        assert(isl68127_decode_pin_w(pin_raw, &pin));
        assert(isl68127_decode_iin_ma(iin_raw, &iin));
        float vin = isl68127_decode_vin_v(vin_raw);
        assert(fabsf(vin - 11.576f) < 0.001f);
        assert(pin >= 161.0f * 1.05f && pin <= 161.0f * 1.30f);
        assert(fabsf(iin / 1000.0f - pin / vin) < 0.01f);

        float out = 1.0f;
        assert(!isl68127_decode_pin_w(NULL, &out) && isnan(out));
        assert(!isl68127_decode_iin_ma(NULL, &out) && isnan(out));
        assert(!isl68127_decode_pin_w(pin_raw, NULL));
        assert(!isl68127_decode_iin_ma(iin_raw, NULL));
    }

    puts("ISL68127 decode tests passed");
    return 0;
}
