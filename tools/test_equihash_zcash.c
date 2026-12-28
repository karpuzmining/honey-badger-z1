#include <stdio.h>
#include <string.h>
#include <stdbool.h>

#include "equihash_zcash.h"

static int failures = 0;

static void expect_true(const char * name, bool value)
{
    if (!value) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

static void expect_false(const char * name, bool value)
{
    if (value) {
        fprintf(stderr, "FAIL: %s\n", name);
        failures++;
    }
}

int main(void)
{
    uint8_t header[ZCASH_POW_HEADER_LEN];
    uint8_t solution[ZCASH_SOLUTION_LEN];

    memset(header, 0, sizeof(header));
    header[0] = ZCASH_BLOCK_VERSION;
    memset(solution, 0, sizeof(solution));

    expect_true("n is 200", ZCASH_EQUIHASH_N == 200);
    expect_true("k is 9", ZCASH_EQUIHASH_K == 9);
    expect_true("pow header is 140 bytes", ZCASH_POW_HEADER_LEN == 140);
    expect_true("nonce is 32 bytes at offset 108",
                ZCASH_HEADER_NONCE_OFFSET == 108 && ZCASH_HEADER_NONCE_LEN == 32);
    expect_true("solution is 1344 bytes", ZCASH_SOLUTION_LEN == 1344);
    expect_true("full header is 1487 bytes", ZCASH_FULL_HEADER_LEN == 1487);
    expect_true("512 indices of 21 bits",
                ZCASH_EQUIHASH_INDEX_COUNT == 512 && ZCASH_EQUIHASH_INDEX_BITS == 21);
    expect_true("compactSize(1344) is fd 40 05",
                ZCASH_SOLUTION_COMPACT_SIZE_0 == 0xfd
                && ZCASH_SOLUTION_COMPACT_SIZE_1 == 0x40
                && ZCASH_SOLUTION_COMPACT_SIZE_2 == 0x05);

    expect_true("version 4 header is accepted",
                equihash_zcash_pow_header_is_well_formed(header, sizeof(header)));
    header[0] = 3;
    expect_false("version 3 header is rejected",
                 equihash_zcash_pow_header_is_well_formed(header, sizeof(header)));
    header[0] = ZCASH_BLOCK_VERSION;
    expect_false("short header is rejected",
                 equihash_zcash_pow_header_is_well_formed(header, sizeof(header) - 1));
    expect_true("1344-byte solution encoding is accepted",
                equihash_zcash_solution_encoding_is_well_formed(solution, sizeof(solution)));
    expect_false("short solution encoding is rejected",
                 equihash_zcash_solution_encoding_is_well_formed(solution, sizeof(solution) - 1));

    if (failures != 0) {
        fprintf(stderr, "%d Equihash/Zcash checks failed\n", failures);
        return 1;
    }

    printf("Equihash/Zcash public-spec checks passed\n");
    return 0;
}
