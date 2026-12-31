#include "equihash_verify.h"

#include <string.h>

/* =========================================================================
 * Self-contained BLAKE2b (RFC 7693) with 16-byte personalization support
 * ========================================================================= */

static const uint64_t BLAKE2B_IV[8] = {
    0x6a09e667f3bcc908ULL, 0xbb67ae8584caa73bULL,
    0x3c6ef372fe94f82bULL, 0xa54ff53a5f1d36f1ULL,
    0x510e527fade682d1ULL, 0x9b05688c2b3e6c1fULL,
    0x1f83d9abfb41bd6bULL, 0x5be0cd19137e2179ULL
};

static const uint8_t BLAKE2B_SIGMA[12][16] = {
    {  0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15 },
    { 14, 10,  4,  8,  9, 15, 13,  6,  1, 12,  0,  2, 11,  7,  5,  3 },
    { 11,  8, 12,  0,  5,  2, 15, 13, 10, 14,  3,  6,  7,  1,  9,  4 },
    {  7,  9,  3,  1, 13, 12, 11, 14,  2,  6,  5, 10,  4,  0, 15,  8 },
    {  9,  0,  5,  7,  2,  4, 10, 15, 14,  1, 11, 12,  6,  8,  3, 13 },
    {  2, 12,  6, 10,  0, 11,  8,  3,  4, 13,  7,  5, 15, 14,  1,  9 },
    { 12,  5,  1, 15, 14, 13,  4, 10,  0,  7,  6,  3,  9,  2,  8, 11 },
    { 13, 11,  7, 14, 12,  1,  3,  9,  5,  0, 15,  4,  8,  6,  2, 10 },
    {  6, 15, 14,  9, 11,  3,  0,  8, 12,  2, 13,  7,  1,  4, 10,  5 },
    { 10,  2,  8,  4,  7,  6,  1,  5, 15, 11,  9, 14,  3, 12, 13,  0 },
    {  0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 15 },
    { 14, 10,  4,  8,  9, 15, 13,  6,  1, 12,  0,  2, 11,  7,  5,  3 }
};

typedef struct {
    uint64_t h[8];
    uint64_t t[2];
    uint8_t buf[128];
    size_t buf_len;
    size_t out_len;
} blake2b_state_t;

static inline uint64_t rotr64(uint64_t x, unsigned n)
{
    return (x >> n) | (x << (64u - n));
}

static inline uint64_t load64_le(const uint8_t p[8])
{
    return ((uint64_t)p[0])
         | ((uint64_t)p[1] << 8)
         | ((uint64_t)p[2] << 16)
         | ((uint64_t)p[3] << 24)
         | ((uint64_t)p[4] << 32)
         | ((uint64_t)p[5] << 40)
         | ((uint64_t)p[6] << 48)
         | ((uint64_t)p[7] << 56);
}

static inline void store64_le(uint8_t p[8], uint64_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
    p[4] = (uint8_t)((v >> 32) & 0xFFu);
    p[5] = (uint8_t)((v >> 40) & 0xFFu);
    p[6] = (uint8_t)((v >> 48) & 0xFFu);
    p[7] = (uint8_t)((v >> 56) & 0xFFu);
}

static void blake2b_compress(blake2b_state_t * st, const uint8_t block[128], bool last)
{
    uint64_t m[16];
    uint64_t v[16];

    for (int i = 0; i < 16; i++) {
        m[i] = load64_le(block + i * 8);
    }
    for (int i = 0; i < 8; i++) {
        v[i] = st->h[i];
        v[i + 8] = BLAKE2B_IV[i];
    }
    v[12] ^= st->t[0];
    v[13] ^= st->t[1];
    if (last) {
        v[14] = ~v[14];
    }

#define B2B_G(r, i, a, b, c, d)                                       \
    do {                                                              \
        (a) = (a) + (b) + m[BLAKE2B_SIGMA[(r)][2 * (i) + 0]];         \
        (d) = rotr64((d) ^ (a), 32);                                  \
        (c) = (c) + (d);                                              \
        (b) = rotr64((b) ^ (c), 24);                                  \
        (a) = (a) + (b) + m[BLAKE2B_SIGMA[(r)][2 * (i) + 1]];         \
        (d) = rotr64((d) ^ (a), 16);                                  \
        (c) = (c) + (d);                                              \
        (b) = rotr64((b) ^ (c), 63);                                  \
    } while (0)

    for (int r = 0; r < 12; r++) {
        B2B_G(r, 0, v[0], v[4], v[8],  v[12]);
        B2B_G(r, 1, v[1], v[5], v[9],  v[13]);
        B2B_G(r, 2, v[2], v[6], v[10], v[14]);
        B2B_G(r, 3, v[3], v[7], v[11], v[15]);
        B2B_G(r, 4, v[0], v[5], v[10], v[15]);
        B2B_G(r, 5, v[1], v[6], v[11], v[12]);
        B2B_G(r, 6, v[2], v[7], v[8],  v[13]);
        B2B_G(r, 7, v[3], v[4], v[9],  v[14]);
    }
#undef B2B_G

    for (int i = 0; i < 8; i++) {
        st->h[i] ^= v[i] ^ v[i + 8];
    }
}

static void blake2b_init_zcash_equihash(blake2b_state_t * st)
{
    uint8_t param[64];
    memset(param, 0, sizeof(param));
    param[0] = 50u;  /* digest length: (512 / 200) * (200 / 8) = 50 bytes */
    param[1] = 0u;   /* key length */
    param[2] = 1u;   /* fanout */
    param[3] = 1u;   /* depth */
    /* Personalization at bytes 48..63: "ZcashPoW" || le32(200) || le32(9) */
    memcpy(param + 48, "ZcashPoW", 8);
    param[56] = (uint8_t)(ZCASH_EQUIHASH_N & 0xFFu);
    param[57] = (uint8_t)((ZCASH_EQUIHASH_N >> 8) & 0xFFu);
    param[58] = 0u;
    param[59] = 0u;
    param[60] = (uint8_t)(ZCASH_EQUIHASH_K & 0xFFu);
    param[61] = 0u;
    param[62] = 0u;
    param[63] = 0u;

    for (int i = 0; i < 8; i++) {
        st->h[i] = BLAKE2B_IV[i] ^ load64_le(param + i * 8);
    }
    st->t[0] = 0;
    st->t[1] = 0;
    st->buf_len = 0;
    st->out_len = 50u;
}

static void blake2b_update(blake2b_state_t * st, const uint8_t * data, size_t len)
{
    for (size_t i = 0; i < len; i++) {
        if (st->buf_len == 128u) {
            st->t[0] += 128u;
            if (st->t[0] < 128u) {
                st->t[1]++;
            }
            blake2b_compress(st, st->buf, false);
            st->buf_len = 0;
        }
        st->buf[st->buf_len++] = data[i];
    }
}

static void blake2b_final(blake2b_state_t * st, uint8_t * out)
{
    st->t[0] += st->buf_len;
    if (st->t[0] < st->buf_len) {
        st->t[1]++;
    }
    while (st->buf_len < 128u) {
        st->buf[st->buf_len++] = 0u;
    }
    blake2b_compress(st, st->buf, true);

    uint8_t full[64];
    for (int i = 0; i < 8; i++) {
        store64_le(full + i * 8, st->h[i]);
    }
    memcpy(out, full, st->out_len);
}

/* =========================================================================
 * Self-contained SHA-256 (FIPS 180-4) for double-SHA256 PoW target check
 * ========================================================================= */

static const uint32_t SHA256_K[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u,
    0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u,
    0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu,
    0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u,
    0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u,
    0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u,
    0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u,
    0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u,
    0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

typedef struct {
    uint32_t h[8];
    uint64_t total_len;
    uint8_t buf[64];
    size_t buf_len;
} sha256_state_t;

static inline uint32_t rotr32(uint32_t x, unsigned n)
{
    return (x >> n) | (x << (32u - n));
}

static void sha256_compress(sha256_state_t * st, const uint8_t block[64])
{
    uint32_t w[64];
    for (int i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4 + 0] << 24)
             | ((uint32_t)block[i * 4 + 1] << 16)
             | ((uint32_t)block[i * 4 + 2] << 8)
             | ((uint32_t)block[i * 4 + 3]);
    }
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }

    uint32_t a = st->h[0], b = st->h[1], c = st->h[2], d = st->h[3];
    uint32_t e = st->h[4], f = st->h[5], g = st->h[6], h = st->h[7];

    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + SHA256_K[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;

        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }

    st->h[0] += a; st->h[1] += b; st->h[2] += c; st->h[3] += d;
    st->h[4] += e; st->h[5] += f; st->h[6] += g; st->h[7] += h;
}

static void sha256_init(sha256_state_t * st)
{
    st->h[0] = 0x6a09e667u; st->h[1] = 0xbb67ae85u;
    st->h[2] = 0x3c6ef372u; st->h[3] = 0xa54ff53au;
    st->h[4] = 0x510e527fu; st->h[5] = 0x9b05688cu;
    st->h[6] = 0x1f83d9abu; st->h[7] = 0x5be0cd19u;
    st->total_len = 0;
    st->buf_len = 0;
}

static void sha256_update(sha256_state_t * st, const uint8_t * data, size_t len)
{
    st->total_len += len;
    for (size_t i = 0; i < len; i++) {
        st->buf[st->buf_len++] = data[i];
        if (st->buf_len == 64u) {
            sha256_compress(st, st->buf);
            st->buf_len = 0;
        }
    }
}

static void sha256_final(sha256_state_t * st, uint8_t out[32])
{
    uint64_t bit_len = st->total_len * 8ULL;
    st->buf[st->buf_len++] = 0x80u;
    if (st->buf_len > 56u) {
        while (st->buf_len < 64u) {
            st->buf[st->buf_len++] = 0u;
        }
        sha256_compress(st, st->buf);
        st->buf_len = 0;
    }
    while (st->buf_len < 56u) {
        st->buf[st->buf_len++] = 0u;
    }
    for (int i = 7; i >= 0; i--) {
        st->buf[56 + (7 - i)] = (uint8_t)((bit_len >> (i * 8)) & 0xFFu);
    }
    sha256_compress(st, st->buf);

    for (int i = 0; i < 8; i++) {
        out[i * 4 + 0] = (uint8_t)((st->h[i] >> 24) & 0xFFu);
        out[i * 4 + 1] = (uint8_t)((st->h[i] >> 16) & 0xFFu);
        out[i * 4 + 2] = (uint8_t)((st->h[i] >> 8) & 0xFFu);
        out[i * 4 + 3] = (uint8_t)(st->h[i] & 0xFFu);
    }
}

/* =========================================================================
 * Equihash (n=200, k=9) solution verification
 * ========================================================================= */

#define EQUIHASH_HASH_BYTES 25u /* 200 / 8 */
#define EQUIHASH_COLLISION_BITS 20u

bool equihash_zcash_unpack_indices(const uint8_t solution[ZCASH_SOLUTION_LEN],
                                   uint32_t out_indices[ZCASH_EQUIHASH_INDEX_COUNT])
{
    if (solution == NULL || out_indices == NULL) {
        return false;
    }

    uint32_t acc = 0;
    unsigned acc_bits = 0;
    size_t out_i = 0;

    for (size_t i = 0; i < ZCASH_SOLUTION_LEN; i++) {
        acc = (acc << 8) | solution[i];
        acc_bits += 8u;
        while (acc_bits >= ZCASH_EQUIHASH_INDEX_BITS && out_i < ZCASH_EQUIHASH_INDEX_COUNT) {
            acc_bits -= ZCASH_EQUIHASH_INDEX_BITS;
            out_indices[out_i++] = (acc >> acc_bits) & ((1u << ZCASH_EQUIHASH_INDEX_BITS) - 1u);
        }
    }

    return out_i == ZCASH_EQUIHASH_INDEX_COUNT && acc_bits == 0u;
}

static bool has_distinct_indices(const uint32_t indices[ZCASH_EQUIHASH_INDEX_COUNT])
{
    /* In-place heapsort on a local 2 KB copy (avoids qsort callback overhead). */
    uint32_t sorted[ZCASH_EQUIHASH_INDEX_COUNT];
    memcpy(sorted, indices, sizeof(sorted));

    const size_t n = ZCASH_EQUIHASH_INDEX_COUNT;
    for (size_t start = n / 2; start > 0; start--) {
        size_t root = start - 1;
        while (root * 2 + 1 < n) {
            size_t child = root * 2 + 1;
            if (child + 1 < n && sorted[child] < sorted[child + 1]) {
                child++;
            }
            if (sorted[root] < sorted[child]) {
                uint32_t tmp = sorted[root];
                sorted[root] = sorted[child];
                sorted[child] = tmp;
                root = child;
            } else {
                break;
            }
        }
    }
    for (size_t end = n - 1; end > 0; end--) {
        uint32_t tmp = sorted[end];
        sorted[end] = sorted[0];
        sorted[0] = tmp;
        size_t root = 0;
        while (root * 2 + 1 < end) {
            size_t child = root * 2 + 1;
            if (child + 1 < end && sorted[child] < sorted[child + 1]) {
                child++;
            }
            if (sorted[root] < sorted[child]) {
                uint32_t t2 = sorted[root];
                sorted[root] = sorted[child];
                sorted[child] = t2;
                root = child;
            } else {
                break;
            }
        }
    }

    for (size_t i = 1; i < n; i++) {
        if (sorted[i] == sorted[i - 1]) {
            return false;
        }
    }
    return true;
}

static bool leading_bits_are_zero(const uint8_t hash[EQUIHASH_HASH_BYTES], unsigned bit_count)
{
    unsigned full_bytes = bit_count / 8u;
    unsigned rem_bits = bit_count % 8u;

    for (unsigned i = 0; i < full_bytes; i++) {
        if (hash[i] != 0u) {
            return false;
        }
    }
    if (rem_bits > 0u) {
        uint8_t mask = (uint8_t)(0xFFu << (8u - rem_bits));
        if ((hash[full_bytes] & mask) != 0u) {
            return false;
        }
    }
    return true;
}

static void compute_leaf_hash(const blake2b_state_t * base_state,
                              uint32_t index,
                              uint8_t out_hash[EQUIHASH_HASH_BYTES])
{
    blake2b_state_t st = *base_state;
    uint32_t block_idx = index >> 1;
    uint8_t le_idx[4] = {
        (uint8_t)(block_idx & 0xFFu),
        (uint8_t)((block_idx >> 8) & 0xFFu),
        (uint8_t)((block_idx >> 16) & 0xFFu),
        (uint8_t)((block_idx >> 24) & 0xFFu),
    };
    blake2b_update(&st, le_idx, sizeof(le_idx));

    uint8_t digest[50];
    blake2b_final(&st, digest);
    memcpy(out_hash, digest + ((index & 1u) ? EQUIHASH_HASH_BYTES : 0u), EQUIHASH_HASH_BYTES);
}

bool equihash_zcash_pack_indices(const uint32_t indices[ZCASH_EQUIHASH_INDEX_COUNT],
                                 uint8_t out_solution[ZCASH_SOLUTION_LEN])
{
    if (indices == NULL || out_solution == NULL) {
        return false;
    }

    uint32_t acc = 0;
    unsigned acc_bits = 0;
    size_t out_i = 0;
    const uint32_t mask = (1u << ZCASH_EQUIHASH_INDEX_BITS) - 1u;

    for (size_t i = 0; i < ZCASH_EQUIHASH_INDEX_COUNT; i++) {
        if ((indices[i] & ~mask) != 0u) {
            return false;
        }
        acc = (acc << ZCASH_EQUIHASH_INDEX_BITS) | indices[i];
        acc_bits += ZCASH_EQUIHASH_INDEX_BITS;
        while (acc_bits >= 8u && out_i < ZCASH_SOLUTION_LEN) {
            acc_bits -= 8u;
            out_solution[out_i++] = (uint8_t)((acc >> acc_bits) & 0xFFu);
        }
    }

    return out_i == ZCASH_SOLUTION_LEN && acc_bits == 0u;
}

static void canonicalize_subtree(uint32_t * indices, unsigned level)
{
    if (level == 0u) {
        return;
    }
    size_t half = (size_t)1u << (level - 1u);
    canonicalize_subtree(indices, level - 1u);
    canonicalize_subtree(indices + half, level - 1u);
    if (indices[0] > indices[half]) {
        for (size_t i = 0; i < half; i++) {
            uint32_t tmp = indices[i];
            indices[i] = indices[half + i];
            indices[half + i] = tmp;
        }
    }
}

bool equihash_zcash_canonicalize_solution(const uint8_t solution[ZCASH_SOLUTION_LEN],
                                          uint8_t out_solution[ZCASH_SOLUTION_LEN])
{
    uint32_t indices[ZCASH_EQUIHASH_INDEX_COUNT];
    if (!equihash_zcash_unpack_indices(solution, indices)) {
        return false;
    }
    canonicalize_subtree(indices, ZCASH_EQUIHASH_K);
    return equihash_zcash_pack_indices(indices, out_solution);
}

static bool verify_subtree(const blake2b_state_t * base_state,
                           const uint32_t * indices,
                           size_t base_offset,
                           unsigned level,
                           uint8_t out_xor[EQUIHASH_HASH_BYTES],
                           equihash_verify_diag_t * out_diag)
{
    if (level == 0u) {
        compute_leaf_hash(base_state, indices[0], out_xor);
        return true;
    }

    size_t half = (size_t)1u << (level - 1u);
    /* Canonical subtree order: left subtree starts with a strictly smaller index. */
    if (indices[0] >= indices[half]) {
        if (out_diag != NULL) {
            out_diag->reason = EQUIHASH_VERIFY_ORDER;
            out_diag->fail_level = (uint8_t)level;
            out_diag->fail_index = (uint16_t)base_offset;
        }
        return false;
    }

    uint8_t left[EQUIHASH_HASH_BYTES];
    uint8_t right[EQUIHASH_HASH_BYTES];

    if (!verify_subtree(base_state, indices, base_offset, level - 1u, left, out_diag)) {
        return false;
    }
    if (!verify_subtree(base_state, indices + half, base_offset + half, level - 1u, right, out_diag)) {
        return false;
    }

    for (size_t i = 0; i < EQUIHASH_HASH_BYTES; i++) {
        out_xor[i] = left[i] ^ right[i];
    }

    unsigned zero_bits = (level == ZCASH_EQUIHASH_K)
        ? ZCASH_EQUIHASH_N
        : (level * EQUIHASH_COLLISION_BITS);
    if (!leading_bits_are_zero(out_xor, zero_bits)) {
        if (out_diag != NULL) {
            out_diag->reason = EQUIHASH_VERIFY_COLLISION;
            out_diag->fail_level = (uint8_t)level;
            out_diag->fail_index = (uint16_t)base_offset;
        }
        return false;
    }
    return true;
}

bool equihash_zcash_verify_solution_diag(const uint8_t header140[ZCASH_POW_HEADER_LEN],
                                         const uint8_t solution[ZCASH_SOLUTION_LEN],
                                         equihash_verify_diag_t * out_diag)
{
    if (out_diag != NULL) {
        memset(out_diag, 0, sizeof(*out_diag));
    }

    if (!equihash_zcash_pow_header_is_well_formed(header140, ZCASH_POW_HEADER_LEN) ||
        !equihash_zcash_solution_encoding_is_well_formed(solution, ZCASH_SOLUTION_LEN)) {
        if (out_diag != NULL) {
            out_diag->reason = EQUIHASH_VERIFY_BAD_FORMAT;
        }
        return false;
    }

    uint32_t indices[ZCASH_EQUIHASH_INDEX_COUNT];
    if (!equihash_zcash_unpack_indices(solution, indices)) {
        if (out_diag != NULL) {
            out_diag->reason = EQUIHASH_VERIFY_BAD_FORMAT;
        }
        return false;
    }

    if (!has_distinct_indices(indices)) {
        if (out_diag != NULL) {
            out_diag->reason = EQUIHASH_VERIFY_DUPLICATE;
        }
        return false;
    }

    /* Fast canonical-order precheck across all internal nodes before hashing. */
    for (unsigned level = 1u; level <= ZCASH_EQUIHASH_K; level++) {
        size_t step = (size_t)1u << level;
        size_t half = step >> 1;
        for (size_t i = 0; i < ZCASH_EQUIHASH_INDEX_COUNT; i += step) {
            if (indices[i] >= indices[i + half]) {
                if (out_diag != NULL) {
                    out_diag->reason = EQUIHASH_VERIFY_ORDER;
                    out_diag->fail_level = (uint8_t)level;
                    out_diag->fail_index = (uint16_t)i;
                }
                return false;
            }
        }
    }

    blake2b_state_t base_state;
    blake2b_init_zcash_equihash(&base_state);
    blake2b_update(&base_state, header140, ZCASH_POW_HEADER_LEN);

    uint8_t root_xor[EQUIHASH_HASH_BYTES];
    if (!verify_subtree(&base_state, indices, 0u, ZCASH_EQUIHASH_K, root_xor, out_diag)) {
        return false;
    }

    if (out_diag != NULL) {
        out_diag->reason = EQUIHASH_VERIFY_OK;
    }
    return true;
}

bool equihash_zcash_verify_solution(const uint8_t header140[ZCASH_POW_HEADER_LEN],
                                    const uint8_t solution[ZCASH_SOLUTION_LEN])
{
    return equihash_zcash_verify_solution_diag(header140, solution, NULL);
}

void equihash_zcash_block_hash_be(const uint8_t header140[ZCASH_POW_HEADER_LEN],
                                  const uint8_t solution[ZCASH_SOLUTION_LEN],
                                  uint8_t out_hash_be[ZCASH_STRATUM_TARGET_LEN])
{
    const uint8_t compact_size[ZCASH_SOLUTION_COMPACT_SIZE_LEN] = {
        ZCASH_SOLUTION_COMPACT_SIZE_0,
        ZCASH_SOLUTION_COMPACT_SIZE_1,
        ZCASH_SOLUTION_COMPACT_SIZE_2,
    };

    uint8_t h1[32];
    uint8_t h2[32];

    sha256_state_t st;
    sha256_init(&st);
    sha256_update(&st, header140, ZCASH_POW_HEADER_LEN);
    sha256_update(&st, compact_size, sizeof(compact_size));
    sha256_update(&st, solution, ZCASH_SOLUTION_LEN);
    sha256_final(&st, h1);

    sha256_init(&st);
    sha256_update(&st, h1, sizeof(h1));
    sha256_final(&st, h2);

    for (size_t i = 0; i < 32u; i++) {
        out_hash_be[i] = h2[31u - i];
    }
}

bool equihash_zcash_verify_and_check_target(const uint8_t header140[ZCASH_POW_HEADER_LEN],
                                            const uint8_t solution[ZCASH_SOLUTION_LEN],
                                            const uint8_t target_be[ZCASH_STRATUM_TARGET_LEN],
                                            uint8_t out_hash_be[ZCASH_STRATUM_TARGET_LEN])
{
    if (header140 == NULL || solution == NULL || target_be == NULL || out_hash_be == NULL) {
        return false;
    }

    if (!equihash_zcash_verify_solution(header140, solution)) {
        return false;
    }

    equihash_zcash_block_hash_be(header140, solution, out_hash_be);
    return zcash_stratum_hash_meets_target(out_hash_be, target_be);
}
