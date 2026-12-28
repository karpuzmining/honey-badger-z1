#ifndef EQUIHASH_VERIFY_H_
#define EQUIHASH_VERIFY_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "equihash_zcash.h"
#include "zcash_stratum.h"

/*
 * Zcash Equihash (n=200, k=9) solution verifier and double-SHA256 PoW
 * target checker (Zcash Protocol Specification sections 7.6 and 7.7.1).
 *
 * Pure C11 with no external dependencies so it runs identically on host CI
 * unit tests and on ESP32-S3 FreeRTOS tasks with low stack usage.
 */

/* Unpack 512 x 21-bit big-endian indices from a 1344-byte minimal solution. */
bool equihash_zcash_unpack_indices(const uint8_t solution[ZCASH_SOLUTION_LEN],
                                   uint32_t out_indices[ZCASH_EQUIHASH_INDEX_COUNT]);

/*
 * Verify an Equihash (200, 9) solution against a 140-byte Zcash PoW header.
 * Checks:
 *  - header and solution lengths/well-formedness
 *  - canonical subtree ordering (leftmost leaf index < right sibling's leftmost leaf index)
 *  - global uniqueness of all 512 21-bit indices
 *  - 9-round 20-bit XOR collision tree over BLAKE2b-400 ("ZcashPoW" || le32(200) || le32(9))
 *    producing all 200 zero bits at the root
 */
bool equihash_zcash_verify_solution(const uint8_t header140[ZCASH_POW_HEADER_LEN],
                                    const uint8_t solution[ZCASH_SOLUTION_LEN]);

/*
 * Compute the Zcash block/share hash as a 32-byte big-endian value:
 *   reverse(SHA256(SHA256(header140 || 0xfd 0x40 0x05 || solution1344)))
 */
void equihash_zcash_block_hash_be(const uint8_t header140[ZCASH_POW_HEADER_LEN],
                                  const uint8_t solution[ZCASH_SOLUTION_LEN],
                                  uint8_t out_hash_be[ZCASH_STRATUM_TARGET_LEN]);

/*
 * Full pre-submit share gate: verifies the Equihash (200, 9) solution,
 * computes the double-SHA256 big-endian hash, and checks hash_be <= target_be.
 */
bool equihash_zcash_verify_and_check_target(const uint8_t header140[ZCASH_POW_HEADER_LEN],
                                            const uint8_t solution[ZCASH_SOLUTION_LEN],
                                            const uint8_t target_be[ZCASH_STRATUM_TARGET_LEN],
                                            uint8_t out_hash_be[ZCASH_STRATUM_TARGET_LEN]);

#endif /* EQUIHASH_VERIFY_H_ */
