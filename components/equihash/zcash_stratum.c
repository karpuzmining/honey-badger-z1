#include "zcash_stratum.h"

#include <stdio.h>
#include <string.h>

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return 10 + (c - 'a');
    }
    if (c >= 'A' && c <= 'F') {
        return 10 + (c - 'A');
    }
    return -1;
}

static bool json_safe_string(const char * s)
{
    if (s == NULL) {
        return false;
    }
    for (const unsigned char * p = (const unsigned char *)s; *p != '\0'; p++) {
        if (*p < 0x20u || *p == '"' || *p == '\\') {
            return false;
        }
    }
    return true;
}

bool zcash_hex_decode(const char * hex, uint8_t * out, size_t out_len)
{
    if (hex == NULL || out == NULL) {
        return false;
    }
    if (strlen(hex) != out_len * 2u) {
        return false;
    }
    for (size_t i = 0; i < out_len; i++) {
        int hi = hex_nibble(hex[i * 2u]);
        int lo = hex_nibble(hex[i * 2u + 1u]);
        if (hi < 0 || lo < 0) {
            return false;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

void zcash_hex_encode(const uint8_t * in, size_t in_len, char * out_hex)
{
    static const char LUT[] = "0123456789abcdef";
    for (size_t i = 0; i < in_len; i++) {
        out_hex[i * 2u] = LUT[(in[i] >> 4) & 0x0Fu];
        out_hex[i * 2u + 1u] = LUT[in[i] & 0x0Fu];
    }
    out_hex[in_len * 2u] = '\0';
}

bool zcash_stratum_validate_extranonce(size_t nonce1_len, size_t nonce2_len)
{
    return nonce1_len <= ZCASH_STRATUM_BM1746_MAX_NONCE1
        && (nonce1_len + nonce2_len) == ZCASH_HEADER_NONCE_LEN;
}

bool zcash_stratum_parse_target_hex(const char * target_hex,
                                    uint8_t target_be[ZCASH_STRATUM_TARGET_LEN])
{
    return zcash_hex_decode(target_hex, target_be, ZCASH_STRATUM_TARGET_LEN);
}

bool zcash_stratum_hash_meets_target(const uint8_t hash_be[ZCASH_STRATUM_TARGET_LEN],
                                     const uint8_t target_be[ZCASH_STRATUM_TARGET_LEN])
{
    if (hash_be == NULL || target_be == NULL) {
        return false;
    }
    for (size_t i = 0; i < ZCASH_STRATUM_TARGET_LEN; i++) {
        if (hash_be[i] < target_be[i]) {
            return true;
        }
        if (hash_be[i] > target_be[i]) {
            return false;
        }
    }
    return true;
}

bool zcash_stratum_parse_notify_fields(const char * job_id,
                                       const char * version_hex,
                                       const char * prev_hash_hex,
                                       const char * merkle_root_hex,
                                       const char * reserved_hex,
                                       const char * ntime_hex,
                                       const char * nbits_hex,
                                       bool clean_jobs,
                                       zcash_stratum_job_t * out_job)
{
    if (job_id == NULL || out_job == NULL || !json_safe_string(job_id)) {
        return false;
    }
    size_t job_id_len = strlen(job_id);
    if (job_id_len == 0u || job_id_len >= ZCASH_STRATUM_MAX_JOB_ID_LEN) {
        return false;
    }

    zcash_stratum_job_t tmp;
    memset(&tmp, 0, sizeof(tmp));
    memcpy(tmp.job_id, job_id, job_id_len + 1u);

    if (!zcash_hex_decode(version_hex, tmp.version, sizeof(tmp.version)) ||
        !zcash_hex_decode(prev_hash_hex, tmp.prev_hash, sizeof(tmp.prev_hash)) ||
        !zcash_hex_decode(merkle_root_hex, tmp.merkle_root, sizeof(tmp.merkle_root)) ||
        !zcash_hex_decode(reserved_hex, tmp.reserved, sizeof(tmp.reserved)) ||
        !zcash_hex_decode(ntime_hex, tmp.ntime, sizeof(tmp.ntime)) ||
        !zcash_hex_decode(nbits_hex, tmp.nbits, sizeof(tmp.nbits))) {
        return false;
    }

    uint32_t ver_le = (uint32_t)tmp.version[0]
                    | ((uint32_t)tmp.version[1] << 8)
                    | ((uint32_t)tmp.version[2] << 16)
                    | ((uint32_t)tmp.version[3] << 24);
    if (ver_le < ZCASH_BLOCK_VERSION) {
        return false;
    }

    zcash_hex_encode(tmp.ntime, sizeof(tmp.ntime), tmp.ntime_hex);
    tmp.clean_jobs = clean_jobs;

    *out_job = tmp;
    return true;
}

bool zcash_stratum_build_header(const zcash_stratum_job_t * job,
                                const uint8_t * nonce1, size_t nonce1_len,
                                const uint8_t * nonce2, size_t nonce2_len,
                                uint8_t out_header[ZCASH_POW_HEADER_LEN])
{
    if (job == NULL || out_header == NULL) {
        return false;
    }
    if (!zcash_stratum_validate_extranonce(nonce1_len, nonce2_len)) {
        return false;
    }
    if ((nonce1_len > 0u && nonce1 == NULL) || (nonce2_len > 0u && nonce2 == NULL)) {
        return false;
    }

    memcpy(out_header + 0, job->version, 4u);
    memcpy(out_header + 4, job->prev_hash, 32u);
    memcpy(out_header + 36, job->merkle_root, 32u);
    memcpy(out_header + 68, job->reserved, 32u);
    memcpy(out_header + 100, job->ntime, 4u);
    memcpy(out_header + 104, job->nbits, 4u);
    if (nonce1_len > 0u) {
        memcpy(out_header + ZCASH_HEADER_NONCE_OFFSET, nonce1, nonce1_len);
    }
    if (nonce2_len > 0u) {
        memcpy(out_header + ZCASH_HEADER_NONCE_OFFSET + nonce1_len, nonce2, nonce2_len);
    }

    return equihash_zcash_pow_header_is_well_formed(out_header, ZCASH_POW_HEADER_LEN);
}

bool zcash_stratum_extract_nonce2(const uint8_t header[ZCASH_POW_HEADER_LEN],
                                  size_t nonce1_len,
                                  uint8_t * out_nonce2, size_t nonce2_len)
{
    if (header == NULL || out_nonce2 == NULL) {
        return false;
    }
    if (!zcash_stratum_validate_extranonce(nonce1_len, nonce2_len)) {
        return false;
    }
    memcpy(out_nonce2, header + ZCASH_HEADER_NONCE_OFFSET + nonce1_len, nonce2_len);
    return true;
}

size_t zcash_stratum_format_subscribe(char * buf, size_t buf_len,
                                      uint32_t msg_id,
                                      const char * user_agent,
                                      const char * host,
                                      uint16_t port)
{
    if (buf == NULL || buf_len == 0u || !json_safe_string(user_agent) || !json_safe_string(host)) {
        return 0u;
    }
    int n = snprintf(buf, buf_len,
                     "{\"id\":%u,\"method\":\"mining.subscribe\",\"params\":[\"%s\",null,\"%s\",%u]}\n",
                     (unsigned)msg_id, user_agent, host, (unsigned)port);
    if (n < 0 || (size_t)n >= buf_len) {
        return 0u;
    }
    return (size_t)n;
}

size_t zcash_stratum_format_authorize(char * buf, size_t buf_len,
                                      uint32_t msg_id,
                                      const char * worker,
                                      const char * password)
{
    if (buf == NULL || buf_len == 0u || !json_safe_string(worker) || !json_safe_string(password)) {
        return 0u;
    }
    int n = snprintf(buf, buf_len,
                     "{\"id\":%u,\"method\":\"mining.authorize\",\"params\":[\"%s\",\"%s\"]}\n",
                     (unsigned)msg_id, worker, password);
    if (n < 0 || (size_t)n >= buf_len) {
        return 0u;
    }
    return (size_t)n;
}

size_t zcash_stratum_format_suggest_difficulty(char * buf, size_t buf_len,
                                               uint32_t msg_id, uint32_t difficulty)
{
    if (buf == NULL || buf_len == 0u || difficulty == 0u) {
        return 0u;
    }
    int n = snprintf(buf, buf_len,
                     "{\"id\":%u,\"method\":\"mining.suggest_difficulty\",\"params\":[%u]}\n",
                     (unsigned)msg_id, (unsigned)difficulty);
    if (n < 0 || (size_t)n >= buf_len) {
        return 0u;
    }
    return (size_t)n;
}

size_t zcash_stratum_format_submit(char * buf, size_t buf_len,
                                   uint32_t msg_id,
                                   const char * worker,
                                   const char * job_id,
                                   const char * ntime_hex,
                                   const uint8_t * nonce2, size_t nonce2_len,
                                   const uint8_t solution[ZCASH_SOLUTION_LEN])
{
    if (buf == NULL || buf_len == 0u || solution == NULL || nonce2 == NULL) {
        return 0u;
    }
    if (nonce2_len == 0u || nonce2_len > ZCASH_HEADER_NONCE_LEN) {
        return 0u;
    }
    if (!json_safe_string(worker) || !json_safe_string(job_id) || !json_safe_string(ntime_hex)) {
        return 0u;
    }
    if (strlen(ntime_hex) != 8u) {
        return 0u;
    }

    char nonce2_hex[ZCASH_HEADER_NONCE_LEN * 2u + 1u];
    zcash_hex_encode(nonce2, nonce2_len, nonce2_hex);

    int prefix_len = snprintf(
        buf, buf_len,
        "{\"id\":%u,\"method\":\"mining.submit\",\"params\":[\"%s\",\"%s\",\"%s\",\"%s\",\"fd4005",
        (unsigned)msg_id, worker, job_id, ntime_hex, nonce2_hex);
    if (prefix_len < 0) {
        return 0u;
    }

    size_t sol_hex_bytes = ZCASH_SOLUTION_LEN * 2u;
    const char suffix[] = "\"]}\n";
    size_t suffix_len = sizeof(suffix) - 1u;
    size_t total = (size_t)prefix_len + sol_hex_bytes + suffix_len;
    if (total + 1u > buf_len) {
        return 0u;
    }

    zcash_hex_encode(solution, ZCASH_SOLUTION_LEN, buf + prefix_len);
    memcpy(buf + prefix_len + sol_hex_bytes, suffix, suffix_len + 1u);
    return total;
}
