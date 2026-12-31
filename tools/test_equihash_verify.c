#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "equihash_verify.h"
#include "equihash_zcash.h"
#include "zcash_stratum.h"

/*
 * Zcash mainnet genesis block (block #0, 2016-10-28, public consensus constant).
 * Expected hash (big-endian):
 *   00040fe8ec8471911baa1db1266ea15dd06b4a8a5c453883c000b031973dce08
 */
static const char GENESIS_SOL_HEX[] =
    "000a889f00854b8665cd555f4656f68179d31ccadc1b1f7fb0952726313b1694"
    "1da348284d67add4686121d4e3d930160c1348d8191c25f12b267a6a9c131b50"
    "31cbf8af1f79c9d513076a216ec87ed045fa966e01214ed83ca02dc1797270a4"
    "54720d3206ac7d931a0a680c5c5e099057592570ca9bdf6058343958b31901fc"
    "e1a15a4f38fd347750912e14004c73dfe588b903b6c03166582eeaf30529b140"
    "72a7b3079e3a684601b9b3024054201f7440b0ee9eb1a7120ff43f713735494a"
    "a27b1f8bab60d7f398bca14f6abb2adbf29b04099121438a7974b078a11635b5"
    "94e9170f1086140b4173822dd697894483e1c6b4e8b8dcd5cb12ca4903bc61e1"
    "08871d4d915a9093c18ac9b02b6716ce1013ca2c1174e319c1a570215bc9ab5f"
    "7564765f7be20524dc3fdf8aa356fd94d445e05ab165ad8bb4a0db096c097618"
    "c81098f91443c719416d39837af6de85015dca0de89462b1d8386758b2cf8a99"
    "e00953b308032ae44c35e05eb71842922eb69797f68813b59caf266cb6c21356"
    "9ae3280505421a7e3a0a37fdf8e2ea354fc5422816655394a9454bac542a9298"
    "f176e211020d63dee6852c40de02267e2fc9d5e1ff2ad9309506f02a1a71a050"
    "1b16d0d36f70cdfd8de78116c0c506ee0b8ddfdeb561acadf31746b5a9dd32c2"
    "1930884397fb1682164cb565cc14e089d66635a32618f7eb05fe05082b8a3fae"
    "620571660a6b89886eac53dec109d7cbb6930ca698a168f301a950be152da1be"
    "2b9e07516995e20baceebecb5579d7cdbc16d09f3a50cb3c7dffe33f26686d4f"
    "f3f8946ee6475e98cf7b3cf9062b6966e838f865ff3de5fb064a37a21da7bb8d"
    "fd2501a29e184f207caaba364f36f2329a77515dcb710e29ffbf73e2bbd773fa"
    "b1f9a6b005567affff605c132e4e4dd69f36bd201005458cfbd2c658701eb2a7"
    "00251cefd886b1e674ae816d3f719bac64be649c172ba27a4fd55947d95d53ba"
    "4cbc73de97b8af5ed4840b659370c556e7376457f51e5ebb66018849923db82c"
    "1c9a819f173cccdb8f3324b239609a300018d0fb094adf5bd7cbb3834c69e6d0"
    "b3798065c525b20f040e965e1a161af78ff7561cd874f5f1b75aa0bc77f72058"
    "9e1b810f831eac5073e6dd46d00a2793f70f7427f0f798f2f53a67e615e65d35"
    "6e66fe40609a958a05edb4c175bcc383ea0530e67ddbe479a898943c6e3074c6"
    "fcc252d6014de3a3d292b03f0d88d312fe221be7be7e3c59d07fa0f2f4029e36"
    "4f1f355c5d01fa53770d0cd76d82bf7e60f6903bc1beb772e6fde4a70be51d9c"
    "7e03c8d6d8dfb361a234ba47c470fe630820bbd920715621b9fbedb49fcee165"
    "ead0875e6c2b1af16f50b5d6140cc981122fcbcf7c5a4e3772b3661b628e0838"
    "0abc545957e59f634705b1bbde2f0b4e055a5ec5676d859be77e20962b645e05"
    "1a880fddb0180b4555789e1f9344a436a84dc5579e2553f1e5fb0a599c137be3"
    "6cabbed0319831fea3fddf94ddc7971e4bcf02cdc93294a9aab3e3b13e3b0582"
    "35b4f4ec06ba4ceaa49d675b4ba80716f3bc6976b1fbf9c8bf1f3e3a4dc1cd83"
    "ef9cf816667fb94f1e923ff63fef072e6a19321e4812f96cb0ffa864da50ad74"
    "deb76917a336f31dce03ed5f0303aad5e6a83634f9fcc371096f8288b8f02ddd"
    "ed5ff1bb9d49331e4a84dbe1543164438fde9ad71dab024779dcdde0b6602b5a"
    "e0a6265c14b94edd83b37403f4b78fcd2ed555b596402c28ee81d87a909c4e87"
    "22b30c71ecdd861b05f61f8b1231795c76adba2fdefa451b283a5d527955b9f3"
    "de1b9828e7b2e74123dd47062ddcc09b05e7fa13cb2212a6fdbc65d7e852cec4"
    "63ec6fd929f5b8483cf3052113b13dac91b69f49d1b7d1aec01c4a68e41ce157";

static void build_zcash_genesis_header(uint8_t header[ZCASH_POW_HEADER_LEN])
{
    memset(header, 0, ZCASH_POW_HEADER_LEN);

    /* nVersion = 4 (LE32) */
    header[0] = 0x04u;

    /* hashPrevBlock = 32 zero bytes (bytes 4..35) */

    /* hashMerkleRoot = 0xc4eaa58879081de3c24a7b117ed2b28300e7ec4c4c1dff1d3f1268b7857a4ddb (LE) */
    uint8_t merkle_be[32];
    assert(zcash_hex_decode("c4eaa58879081de3c24a7b117ed2b28300e7ec4c4c1dff1d3f1268b7857a4ddb",
                            merkle_be, sizeof(merkle_be)));
    for (size_t i = 0; i < 32u; i++) {
        header[36u + i] = merkle_be[31u - i];
    }

    /* hashReserved = 32 zero bytes (bytes 68..99) */

    /* nTime = 1477641360 = 0x58130490 (LE32) */
    uint32_t ntime = 1477641360u;
    header[100] = (uint8_t)(ntime & 0xFFu);
    header[101] = (uint8_t)((ntime >> 8) & 0xFFu);
    header[102] = (uint8_t)((ntime >> 16) & 0xFFu);
    header[103] = (uint8_t)((ntime >> 24) & 0xFFu);

    /* nBits = 0x1f07ffff (LE32) */
    uint32_t nbits = 0x1f07ffffu;
    header[104] = (uint8_t)(nbits & 0xFFu);
    header[105] = (uint8_t)((nbits >> 8) & 0xFFu);
    header[106] = (uint8_t)((nbits >> 16) & 0xFFu);
    header[107] = (uint8_t)((nbits >> 24) & 0xFFu);

    /* nNonce = 0x0000...1257 (LE uint256 at bytes 108..139) */
    header[108] = 0x57u;
    header[109] = 0x12u;
}

static void pack_indices(const uint32_t indices[ZCASH_EQUIHASH_INDEX_COUNT],
                         uint8_t out[ZCASH_SOLUTION_LEN])
{
    memset(out, 0, ZCASH_SOLUTION_LEN);
    uint32_t acc = 0;
    unsigned acc_bits = 0;
    size_t out_i = 0;
    for (size_t i = 0; i < ZCASH_EQUIHASH_INDEX_COUNT; i++) {
        acc = (acc << ZCASH_EQUIHASH_INDEX_BITS) | (indices[i] & ((1u << ZCASH_EQUIHASH_INDEX_BITS) - 1u));
        acc_bits += ZCASH_EQUIHASH_INDEX_BITS;
        while (acc_bits >= 8u) {
            acc_bits -= 8u;
            out[out_i++] = (uint8_t)((acc >> acc_bits) & 0xFFu);
        }
    }
    assert(out_i == ZCASH_SOLUTION_LEN && acc_bits == 0u);
}

static void test_genesis_valid_and_hash(void)
{
    uint8_t header[ZCASH_POW_HEADER_LEN];
    uint8_t sol[ZCASH_SOLUTION_LEN];
    build_zcash_genesis_header(header);
    assert(zcash_hex_decode(GENESIS_SOL_HEX, sol, sizeof(sol)));

    /* Unpack and verify 512 distinct indices */
    uint32_t indices[ZCASH_EQUIHASH_INDEX_COUNT];
    assert(equihash_zcash_unpack_indices(sol, indices));

    /* Verify Equihash (200, 9) solution */
    assert(equihash_zcash_verify_solution(header, sol));

    /* Verify exact double-SHA256 genesis block hash */
    uint8_t hash_be[ZCASH_STRATUM_TARGET_LEN];
    equihash_zcash_block_hash_be(header, sol, hash_be);

    char hash_hex[65];
    zcash_hex_encode(hash_be, sizeof(hash_be), hash_hex);
    assert(strcmp(hash_hex, "00040fe8ec8471911baa1db1266ea15dd06b4a8a5c453883c000b031973dce08") == 0);

    /* Target check: passes at genesis target 0x0007ffff..., fails at stricter target */
    uint8_t easy_target[32];
    uint8_t hard_target[32];
    assert(zcash_stratum_parse_target_hex(
        "0007ffff00000000000000000000000000000000000000000000000000000000", easy_target));
    assert(zcash_stratum_parse_target_hex(
        "0000ffff00000000000000000000000000000000000000000000000000000000", hard_target));

    uint8_t checked_hash[32];
    assert(equihash_zcash_verify_and_check_target(header, sol, easy_target, checked_hash));
    assert(memcmp(checked_hash, hash_be, 32u) == 0);
    assert(!equihash_zcash_verify_and_check_target(header, sol, hard_target, checked_hash));
}

static void test_negative_cases(void)
{
    uint8_t header[ZCASH_POW_HEADER_LEN];
    uint8_t sol[ZCASH_SOLUTION_LEN];
    build_zcash_genesis_header(header);
    assert(zcash_hex_decode(GENESIS_SOL_HEX, sol, sizeof(sol)));

    /* Flipping a single bit in header invalidates the solution */
    uint8_t bad_header[ZCASH_POW_HEADER_LEN];
    memcpy(bad_header, header, sizeof(bad_header));
    bad_header[108] ^= 0x01u;
    assert(!equihash_zcash_verify_solution(bad_header, sol));

    /* Flipping a single bit in solution invalidates it */
    uint8_t bad_sol[ZCASH_SOLUTION_LEN];
    memcpy(bad_sol, sol, sizeof(bad_sol));
    bad_sol[500] ^= 0x01u;
    assert(!equihash_zcash_verify_solution(header, bad_sol));

    /* All-zero solution fails (duplicate indices + non-canonical order) */
    memset(bad_sol, 0, sizeof(bad_sol));
    assert(!equihash_zcash_verify_solution(header, bad_sol));

    /* Swapping a sibling leaf pair breaks canonical order */
    uint32_t indices[ZCASH_EQUIHASH_INDEX_COUNT];
    assert(equihash_zcash_unpack_indices(sol, indices));
    uint32_t tmp = indices[0];
    indices[0] = indices[1];
    indices[1] = tmp;
    pack_indices(indices, bad_sol);
    assert(!equihash_zcash_verify_solution(header, bad_sol));

    /* Duplicate index across different subtrees fails */
    assert(equihash_zcash_unpack_indices(sol, indices));
    indices[255] = indices[0];
    pack_indices(indices, bad_sol);
    assert(!equihash_zcash_verify_solution(header, bad_sol));

    /* Diagnostic verifier: valid solution reports OK */
    equihash_verify_diag_t diag;
    assert(equihash_zcash_verify_solution_diag(header, sol, &diag));
    assert(diag.reason == EQUIHASH_VERIFY_OK);

    /* Diagnostic verifier: non-canonical subtree order reports ORDER and canonicalizes back */
    assert(equihash_zcash_unpack_indices(sol, indices));
    tmp = indices[0];
    indices[0] = indices[1];
    indices[1] = tmp;
    assert(equihash_zcash_pack_indices(indices, bad_sol));
    assert(!equihash_zcash_verify_solution_diag(header, bad_sol, &diag));
    assert(diag.reason == EQUIHASH_VERIFY_ORDER);
    assert(diag.fail_level == 1u && diag.fail_index == 0u);
    uint8_t recanon[ZCASH_SOLUTION_LEN];
    assert(equihash_zcash_canonicalize_solution(bad_sol, recanon));
    assert(memcmp(recanon, sol, ZCASH_SOLUTION_LEN) == 0);
    assert(equihash_zcash_verify_solution_diag(header, recanon, &diag));
    assert(diag.reason == EQUIHASH_VERIFY_OK);

    /* Diagnostic verifier: duplicate index (with canonical order) reports DUPLICATE */
    assert(equihash_zcash_unpack_indices(sol, indices));
    indices[255] = indices[0];
    assert(equihash_zcash_pack_indices(indices, bad_sol));
    assert(equihash_zcash_canonicalize_solution(bad_sol, recanon));
    assert(!equihash_zcash_verify_solution_diag(header, recanon, &diag));
    assert(diag.reason == EQUIHASH_VERIFY_DUPLICATE);

    /* Diagnostic verifier: wrong header reports COLLISION at level 1, index 0 */
    uint8_t bad_hdr[ZCASH_POW_HEADER_LEN];
    memcpy(bad_hdr, header, sizeof(bad_hdr));
    bad_hdr[139] ^= 0x01u;
    assert(!equihash_zcash_verify_solution_diag(bad_hdr, sol, &diag));
    assert(diag.reason == EQUIHASH_VERIFY_COLLISION);
    assert(diag.fail_level == 1u && diag.fail_index == 0u);
}

int main(void)
{
    test_genesis_valid_and_hash();
    test_negative_cases();
    printf("equihash_verify host tests passed (including Zcash mainnet genesis block #0)\n");
    return 0;
}
