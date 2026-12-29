#include "bm1746_tmp451.h"

#include <stddef.h>

bool bm1746_tmp451_decode_reply(uint32_t reply, uint8_t tmp_reg, uint8_t * out_byte)
{
    if (out_byte == NULL) {
        return false;
    }
    if ((reply & 0x01000000u) == 0u) {
        return false;
    }
    if (((reply >> 17) & 0x7Fu) != BM1746_TMP451_ADDR) {
        return false;
    }
    if (((reply >> 8) & 0xFFu) != tmp_reg) {
        return false;
    }
    *out_byte = (uint8_t)(reply & 0xFFu);
    return true;
}

float bm1746_tmp451_convert(uint8_t high, uint8_t low, bool extended)
{
    float whole = extended ? (float)high : (float)(int8_t)high;
    if (extended) {
        whole -= 64.0f;
    }
    return whole + (float)(low >> 4) * 0.0625f;
}
