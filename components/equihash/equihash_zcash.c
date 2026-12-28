#include "equihash_zcash.h"

bool equihash_zcash_pow_header_is_well_formed(const uint8_t * header, size_t len)
{
    if (header == NULL || len != ZCASH_POW_HEADER_LEN) {
        return false;
    }

    /* nVersion is a little-endian int32. Consensus requires version >= 4. */
    uint32_t version = (uint32_t)header[0]
                     | ((uint32_t)header[1] << 8)
                     | ((uint32_t)header[2] << 16)
                     | ((uint32_t)header[3] << 24);
    return version >= ZCASH_BLOCK_VERSION;
}

bool equihash_zcash_solution_encoding_is_well_formed(const uint8_t * solution, size_t len)
{
    return solution != NULL && len == ZCASH_SOLUTION_LEN;
}
