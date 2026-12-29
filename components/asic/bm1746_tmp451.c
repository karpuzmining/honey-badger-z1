#include "bm1746_tmp451.h"

#include <math.h>
#include <stddef.h>

bm1746_tmp451_reply_status_t bm1746_tmp451_check_reply(uint32_t reply, uint8_t extra,
                                                      uint8_t tmp_reg, uint8_t * out_byte)
{
    if ((reply & 0x01000000u) == 0u) {
        return BM1746_TMP451_REPLY_NOT_VALID;
    }
    if (((reply >> 17) & 0x7Fu) != BM1746_TMP451_ADDR) {
        return BM1746_TMP451_REPLY_WRONG_ADDR;
    }
    if (((reply >> 8) & 0xFFu) != tmp_reg) {
        return BM1746_TMP451_REPLY_ECHO_MISMATCH;
    }
    if (extra != 0u) {
        return BM1746_TMP451_REPLY_EXTRA_NONZERO;
    }
    if (out_byte != NULL) {
        *out_byte = (uint8_t)(reply & 0xFFu);
    }
    return BM1746_TMP451_REPLY_OK;
}

const char * bm1746_tmp451_reply_status_str(bm1746_tmp451_reply_status_t status)
{
    switch (status) {
    case BM1746_TMP451_REPLY_OK: return "ok";
    case BM1746_TMP451_REPLY_NOT_VALID: return "valid bit clear";
    case BM1746_TMP451_REPLY_WRONG_ADDR: return "address not 76";
    case BM1746_TMP451_REPLY_ECHO_MISMATCH: return "echo mismatch";
    case BM1746_TMP451_REPLY_EXTRA_NONZERO: return "extra byte nonzero";
    default: return "unknown";
    }
}

bool bm1746_tmp451_decode_reply(uint32_t reply, uint8_t tmp_reg, uint8_t * out_byte)
{
    if (out_byte == NULL) {
        return false;
    }
    return bm1746_tmp451_check_reply(reply, 0u, tmp_reg, out_byte) == BM1746_TMP451_REPLY_OK;
}

float bm1746_tmp451_convert(uint8_t high, uint8_t low, bool extended)
{
    float whole = extended ? (float)high : (float)(int8_t)high;
    if (extended) {
        whole -= 64.0f;
    }
    return whole + (float)(low >> 4) * 0.0625f;
}

void bm1746_tmp451_filter_reset(bm1746_tmp451_filter_t * f)
{
    if (f == NULL) {
        return;
    }
    f->have_prev = false;
    f->prev_c = 0.0f;
    f->have_accepted = false;
    f->accepted_c = 0.0f;
    f->accepted_us = 0;
}

bool bm1746_tmp451_filter_sample(bm1746_tmp451_filter_t * f, float sample_c, int64_t now_us,
                                 float * out_c)
{
    if (f == NULL) {
        return false;
    }
    bool accept = false;
    if (f->have_prev && fabsf(sample_c - f->prev_c) <= BM1746_TMP451_AGREE_C) {
        accept = true;
    } else if (f->have_accepted) {
        float dt_s = (float)(now_us - f->accepted_us) / 1000000.0f;
        if (dt_s < 0.0f) {
            dt_s = 0.0f;
        }
        if (fabsf(sample_c - f->accepted_c) < BM1746_TMP451_MAX_RATE_C_PER_S * dt_s) {
            accept = true;
        }
    }
    f->have_prev = true;
    f->prev_c = sample_c;
    if (!accept) {
        return false;
    }
    f->have_accepted = true;
    f->accepted_c = sample_c;
    f->accepted_us = now_us;
    if (out_c != NULL) {
        *out_c = sample_c;
    }
    return true;
}
