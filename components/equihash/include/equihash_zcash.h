#ifndef EQUIHASH_ZCASH_H_
#define EQUIHASH_ZCASH_H_

#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

/*
 * Public Zcash consensus constants for Equihash 200,9.
 * Source: Zcash Protocol Specification, sections 5.4.1.11, 7.6, and 7.7.1
 * https://zips.z.cash/protocol/protocol.pdf
 *
 * These values describe the coin protocol. They are not a BM1746 UART map.
 */

#define ZCASH_EQUIHASH_N                 200
#define ZCASH_EQUIHASH_K                 9
#define ZCASH_BLOCK_VERSION              4
#define ZCASH_POW_HEADER_LEN             140
#define ZCASH_HEADER_NONCE_OFFSET        108
#define ZCASH_HEADER_NONCE_LEN           32
#define ZCASH_SOLUTION_COMPACT_SIZE_LEN  3
#define ZCASH_SOLUTION_LEN               1344
#define ZCASH_FULL_HEADER_LEN            (ZCASH_POW_HEADER_LEN + ZCASH_SOLUTION_COMPACT_SIZE_LEN + ZCASH_SOLUTION_LEN)
#define ZCASH_EQUIHASH_INDEX_BITS        21
#define ZCASH_EQUIHASH_INDEX_COUNT       512

/* compactSize encoding of 1344: 0xfd followed by little-endian 1344. */
#define ZCASH_SOLUTION_COMPACT_SIZE_0    0xfd
#define ZCASH_SOLUTION_COMPACT_SIZE_1    0x40
#define ZCASH_SOLUTION_COMPACT_SIZE_2    0x05

bool equihash_zcash_pow_header_is_well_formed(const uint8_t * header, size_t len);
bool equihash_zcash_solution_encoding_is_well_formed(const uint8_t * solution, size_t len);

#endif /* EQUIHASH_ZCASH_H_ */
