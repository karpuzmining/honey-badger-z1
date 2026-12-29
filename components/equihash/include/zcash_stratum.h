#ifndef ZCASH_STRATUM_H_
#define ZCASH_STRATUM_H_

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "equihash_zcash.h"

/*
 * Zcash Equihash 200,9 Stratum helpers (ZIP 301).
 *
 * Pure C11, independent of ESP-IDF sockets or JSON libraries so it can be
 * shared between firmware tasks and host unit tests.
 */

#define ZCASH_STRATUM_MAX_JOB_ID_LEN       64u
#define ZCASH_STRATUM_TARGET_LEN           32u
#define ZCASH_STRATUM_TARGET_HEX_LEN       64u
#define ZCASH_STRATUM_BM1746_MAX_NONCE1    18u
#define ZCASH_STRATUM_SOL_HEX_LEN          (6u + ZCASH_SOLUTION_LEN * 2u) /* "fd4005" + 2688 hex */

typedef struct {
    char job_id[ZCASH_STRATUM_MAX_JOB_ID_LEN];
    uint8_t version[4];
    uint8_t prev_hash[32];
    uint8_t merkle_root[32];
    uint8_t reserved[32];
    uint8_t ntime[4];
    uint8_t nbits[4];
    char ntime_hex[9];
    bool clean_jobs;
} zcash_stratum_job_t;

/* Hex utilities */
bool zcash_hex_decode(const char * hex, uint8_t * out, size_t out_len);
void zcash_hex_encode(const uint8_t * in, size_t in_len, char * out_hex);

/* Extranonce layout validation for Zcash Stratum + BM1746 */
bool zcash_stratum_validate_extranonce(size_t nonce1_len, size_t nonce2_len);

/* Target parsing (64 hex chars -> 32-byte big-endian) and 256-bit comparison */
bool zcash_stratum_parse_target_hex(const char * target_hex,
                                    uint8_t target_be[ZCASH_STRATUM_TARGET_LEN]);
bool zcash_stratum_hash_meets_target(const uint8_t hash_be[ZCASH_STRATUM_TARGET_LEN],
                                     const uint8_t target_be[ZCASH_STRATUM_TARGET_LEN]);

/* Populate a job from mining.notify string fields */
bool zcash_stratum_parse_notify_fields(const char * job_id,
                                       const char * version_hex,
                                       const char * prev_hash_hex,
                                       const char * merkle_root_hex,
                                       const char * reserved_hex,
                                       const char * ntime_hex,
                                       const char * nbits_hex,
                                       bool clean_jobs,
                                       zcash_stratum_job_t * out_job);

/* Build the 140-byte Zcash PoW header (version..bits + nonce1 || nonce2) */
bool zcash_stratum_build_header(const zcash_stratum_job_t * job,
                                const uint8_t * nonce1, size_t nonce1_len,
                                const uint8_t * nonce2, size_t nonce2_len,
                                uint8_t out_header[ZCASH_POW_HEADER_LEN]);

/* Extract nonce2 from a 140-byte header after the ASIC patches its 4-byte nonce */
bool zcash_stratum_extract_nonce2(const uint8_t header[ZCASH_POW_HEADER_LEN],
                                  size_t nonce1_len,
                                  uint8_t * out_nonce2, size_t nonce2_len);

/* JSON-RPC line formatters (returns bytes written excluding NUL, or 0 on error) */
size_t zcash_stratum_format_subscribe(char * buf, size_t buf_len,
                                      uint32_t msg_id,
                                      const char * user_agent,
                                      const char * host,
                                      uint16_t port);
size_t zcash_stratum_format_authorize(char * buf, size_t buf_len,
                                      uint32_t msg_id,
                                      const char * worker,
                                      const char * password);
/* BM1746 ticket mask 16 returns results with 16 leading zero bits, equivalent
 * to Zcash share difficulty 8 (65,536 solutions / 8,192 per difficulty). */
#define ZCASH_STRATUM_CHIP_DIFFICULTY 8u
size_t zcash_stratum_format_suggest_difficulty(char * buf, size_t buf_len,
                                               uint32_t msg_id, uint32_t difficulty);
size_t zcash_stratum_format_submit(char * buf, size_t buf_len,
                                   uint32_t msg_id,
                                   const char * worker,
                                   const char * job_id,
                                   const char * ntime_hex,
                                   const uint8_t * nonce2, size_t nonce2_len,
                                   const uint8_t solution[ZCASH_SOLUTION_LEN]);

#endif /* ZCASH_STRATUM_H_ */
