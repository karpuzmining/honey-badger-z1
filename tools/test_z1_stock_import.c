#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "z1_stock_import.h"

typedef enum {
    KV_NONE = 0,
    KV_U8,
    KV_U16,
    KV_U64,
    KV_STR,
    KV_BLOB,
} kv_type_t;

typedef struct {
    char key[32];
    kv_type_t type;
    uint8_t u8;
    uint16_t u16;
    uint64_t u64;
    char str[1536];
    uint8_t blob[2048];
    size_t blob_len;
} mock_kv_t;

typedef struct {
    mock_kv_t items[64];
    size_t count;
    int commits;
} mock_nvs_t;

static mock_kv_t *find_kv(mock_nvs_t *m, const char *key, bool create)
{
    for (size_t i = 0; i < m->count; i++) {
        if (strcmp(m->items[i].key, key) == 0) {
            return &m->items[i];
        }
    }
    if (!create || m->count >= 64) {
        return NULL;
    }
    mock_kv_t *it = &m->items[m->count++];
    memset(it, 0, sizeof(*it));
    snprintf(it->key, sizeof(it->key), "%s", key);
    return it;
}

static bool mock_get_u8(void *ctx, const char *key, uint8_t *out)
{
    mock_kv_t *it = find_kv((mock_nvs_t *)ctx, key, false);
    if (!it || it->type != KV_U8) return false;
    *out = it->u8;
    return true;
}

static bool mock_get_u16(void *ctx, const char *key, uint16_t *out)
{
    mock_kv_t *it = find_kv((mock_nvs_t *)ctx, key, false);
    if (!it || it->type != KV_U16) return false;
    *out = it->u16;
    return true;
}

static bool mock_set_u8(void *ctx, const char *key, uint8_t val)
{
    mock_kv_t *it = find_kv((mock_nvs_t *)ctx, key, true);
    if (!it) return false;
    it->type = KV_U8;
    it->u8 = val;
    return true;
}

static bool mock_set_u16(void *ctx, const char *key, uint16_t val)
{
    mock_kv_t *it = find_kv((mock_nvs_t *)ctx, key, true);
    if (!it) return false;
    it->type = KV_U16;
    it->u16 = val;
    return true;
}

static bool mock_set_u64(void *ctx, const char *key, uint64_t val)
{
    mock_kv_t *it = find_kv((mock_nvs_t *)ctx, key, true);
    if (!it) return false;
    it->type = KV_U64;
    it->u64 = val;
    return true;
}

static bool mock_set_str(void *ctx, const char *key, const char *val)
{
    mock_kv_t *it = find_kv((mock_nvs_t *)ctx, key, true);
    if (!it) return false;
    it->type = KV_STR;
    snprintf(it->str, sizeof(it->str), "%s", val ? val : "");
    return true;
}

static bool mock_get_blob(void *ctx, const char *key, void *out_buf, size_t *inout_len)
{
    mock_kv_t *it = find_kv((mock_nvs_t *)ctx, key, false);
    if (!it || it->type != KV_BLOB) return false;
    if (!out_buf) {
        *inout_len = it->blob_len;
        return true;
    }
    if (*inout_len < it->blob_len) return false;
    memcpy(out_buf, it->blob, it->blob_len);
    *inout_len = it->blob_len;
    return true;
}

static bool mock_commit(void *ctx)
{
    ((mock_nvs_t *)ctx)->commits++;
    return true;
}

static const z1_stock_nvs_ops_t mock_ops = {
    .get_u8 = mock_get_u8,
    .get_u16 = mock_get_u16,
    .set_u8 = mock_set_u8,
    .set_u16 = mock_set_u16,
    .set_u64 = mock_set_u64,
    .set_str = mock_set_str,
    .get_blob = mock_get_blob,
    .commit = mock_commit,
};

static void seed_blob(mock_nvs_t *m, const char *key, const char *data, size_t len)
{
    mock_kv_t *it = find_kv(m, key, true);
    assert(it != NULL);
    it->type = KV_BLOB;
    assert(len <= sizeof(it->blob));
    memcpy(it->blob, data, len);
    it->blob_len = len;
}

static void test_full_import_and_idempotency(void)
{
    mock_nvs_t nvs;
    memset(&nvs, 0, sizeof(nvs));

    /* Pre-existing stale legacy keys */
    mock_set_u16(&nvs, "asicvoltage", 880);
    mock_set_u16(&nvs, "asicfrequency", 900);

    /* Synthetic stock json_cfg blob (with trailing NUL byte like some NVS blobs) */
    const char *valid_json =
        "{"
        "\"wifissid\":\"TestLabNet\","
        "\"wifipass\":\"synthetic-pass-123\","
        "\"hostname\":\"z1-bench\","
        "\"stratumurl\":\"pool.example.org\","
        "\"stratumport\":3340,"
        "\"stratumuser\":\"t1SyntheticWorker.rig01\","
        "\"stratumpass\":\"x\","
        "\"stratumdiff\":512,"
        "\"stratumesub\":1,"
        "\"stratumtls\":0,"
        "\"fbstratumurl\":\"backup.example.org\","
        "\"fbstratumport\":3341,"
        "\"fbstratumuser\":\"t1SyntheticWorker.backup\","
        "\"fbstratumpass\":\"pw\\\"quote\","
        "\"asicfrequency\":850,"
        "\"asicvoltage\":880,"
        "\"autofanspeed\":2,"
        "\"fan1speed\":65,"
        "\"pid_temp\":58,"
        "\"invertscreen\":0,"
        "\"flipscreen\":1,"
        "\"bestdiff\":123456789,"
        "\"nested_ignored\":{\"a\":[1,2,true,null]}"
        "}";

    seed_blob(&nvs, Z1_STOCK_IMPORT_JSON_KEY, valid_json, strlen(valid_json) + 1);

    size_t imported = 0;
    z1_stock_import_result_t res = z1_stock_import_run(&mock_ops, &nvs, &imported);
    assert(res == Z1_STOCK_IMPORT_OK);
    assert(imported == 11);
    assert(nvs.commits == 1);

    /* Verify Wi-Fi and hostname */
    mock_kv_t *ssid = find_kv(&nvs, "wifissid", false);
    mock_kv_t *wpass = find_kv(&nvs, "wifipass", false);
    mock_kv_t *host = find_kv(&nvs, "hostname", false);
    assert(ssid && strcmp(ssid->str, "TestLabNet") == 0);
    assert(wpass && strcmp(wpass->str, "synthetic-pass-123") == 0);
    assert(host && strcmp(host->str, "z1-bench") == 0);

    /* Verify primary pool_1 and fallback pool_2 JSON */
    mock_kv_t *p1 = find_kv(&nvs, "pool_1", false);
    mock_kv_t *p2 = find_kv(&nvs, "pool_2", false);
    assert(p1 && strstr(p1->str, "\"stratumURL\":\"pool.example.org\"") != NULL);
    assert(p1 && strstr(p1->str, "\"stratumPort\":3340") != NULL);
    assert(p1 && strstr(p1->str, "\"stratumUser\":\"t1SyntheticWorker.rig01\"") != NULL);
    assert(p1 && strstr(p1->str, "\"stratumExtranonceSubscribe\":true") != NULL);
    assert(p1 && strstr(p1->str, "\"stratumSuggestedDifficulty\":512") != NULL);

    assert(p2 && strstr(p2->str, "\"stratumURL\":\"backup.example.org\"") != NULL);
    assert(p2 && strstr(p2->str, "\"stratumPort\":3341") != NULL);
    assert(p2 && strstr(p2->str, "\"stratumPassword\":\"pw\\\"quote\"") != NULL);

    /* Existing saved voltage and frequency are preserved. */
    mock_kv_t *vcore = find_kv(&nvs, "asicvoltage", false);
    mock_kv_t *freq_f = find_kv(&nvs, "asicfrequency_f", false);
    mock_kv_t *freq_legacy = find_kv(&nvs, "asicfrequency", false);
    assert(vcore && vcore->u16 == 880);
    assert(freq_f == NULL);
    assert(freq_legacy && freq_legacy->u16 == 900);

    /* Verify other mapped settings */
    assert(find_kv(&nvs, "autofanspeed", false)->u16 == 1);
    assert(find_kv(&nvs, "manualfanspeed", false)->u16 == 65);
    assert(find_kv(&nvs, "temptarget", false)->u16 == 58);
    assert(find_kv(&nvs, "invertscreen", false)->u16 == 0);
    assert(find_kv(&nvs, "rotation", false)->u16 == 0);
    assert(find_kv(&nvs, "bestdiff", false)->u64 == 123456789ULL);

    /* Verify marker set and json_cfg preserved */
    mock_kv_t *marker = find_kv(&nvs, Z1_STOCK_IMPORT_MARKER_KEY, false);
    mock_kv_t *orig_blob = find_kv(&nvs, Z1_STOCK_IMPORT_JSON_KEY, false);
    assert(marker && marker->u8 == 1);
    assert(orig_blob && orig_blob->type == KV_BLOB && orig_blob->blob_len == strlen(valid_json) + 1);

    /* Simulate user manually raising voltage/frequency via API, then rebooting */
    mock_set_u16(&nvs, "asicvoltage", 830);
    mock_set_str(&nvs, "asicfrequency_f", "850");

    size_t imported2 = 99;
    res = z1_stock_import_run(&mock_ops, &nvs, &imported2);
    assert(res == Z1_STOCK_IMPORT_ALREADY_DONE);
    assert(imported2 == 0);
    assert(find_kv(&nvs, "asicvoltage", false)->u16 == 830);
    assert(strcmp(find_kv(&nvs, "asicfrequency_f", false)->str, "850") == 0);
}

static void test_absent_json_cfg_is_harmless(void)
{
    mock_nvs_t nvs;
    memset(&nvs, 0, sizeof(nvs));
    mock_set_u16(&nvs, "asicvoltage", 810);

    size_t imported = 5;
    z1_stock_import_result_t res = z1_stock_import_run(&mock_ops, &nvs, &imported);
    assert(res == Z1_STOCK_IMPORT_NO_STOCK_CFG);
    assert(imported == 0);
    assert(nvs.commits == 0);
    assert(find_kv(&nvs, Z1_STOCK_IMPORT_MARKER_KEY, false) == NULL);
    assert(find_kv(&nvs, "asicvoltage", false)->u16 == 810);
}

static void test_invalid_json_does_not_set_marker(void)
{
    mock_nvs_t nvs;
    memset(&nvs, 0, sizeof(nvs));
    const char *bad = "{\"stratumurl\":\"pool.example.org\", broken";
    seed_blob(&nvs, Z1_STOCK_IMPORT_JSON_KEY, bad, strlen(bad));

    size_t imported = 0;
    z1_stock_import_result_t res = z1_stock_import_run(&mock_ops, &nvs, &imported);
    assert(res == Z1_STOCK_IMPORT_PARSE_ERROR);
    assert(nvs.commits == 0);
    assert(find_kv(&nvs, Z1_STOCK_IMPORT_MARKER_KEY, false) == NULL);
}

static void test_partial_json_without_wifi_preserves_existing_wifi(void)
{
    mock_nvs_t nvs;
    memset(&nvs, 0, sizeof(nvs));
    mock_set_str(&nvs, "wifissid", "ExistingNvsWifi");
    mock_set_str(&nvs, "wifipass", "ExistingNvsPass");

    /* Stock json_cfg often omits Wi-Fi keys (stored in separate NVS keys) */
    const char *partial =
        "{\"stratumurl\":\"zec.example.net\",\"stratumport\":3340,"
        "\"stratumuser\":\"t1TestAddr.miner\",\"stratumpass\":\"x\","
        "\"asicvoltage\":880,\"asicfrequency\":850}";
    seed_blob(&nvs, Z1_STOCK_IMPORT_JSON_KEY, partial, strlen(partial));

    size_t imported = 0;
    z1_stock_import_result_t res = z1_stock_import_run(&mock_ops, &nvs, &imported);
    assert(res == Z1_STOCK_IMPORT_OK);
    assert(imported == 1);
    assert(strcmp(find_kv(&nvs, "wifissid", false)->str, "ExistingNvsWifi") == 0);
    assert(strcmp(find_kv(&nvs, "wifipass", false)->str, "ExistingNvsPass") == 0);
    assert(find_kv(&nvs, "asicvoltage", false) == NULL);
    assert(find_kv(&nvs, "asicfrequency_f", false) == NULL);
    assert(find_kv(&nvs, "pool_1", false) != NULL);
    assert(find_kv(&nvs, "pool_2", false) == NULL);
}


static void test_rotation_mapping(void)
{
    assert(z1_stock_rotation_from_flip(true) == 0);
    assert(z1_stock_rotation_from_flip(false) == 180);
}

static void test_rotation_fix_corrects_stored_180_once(void)
{
    mock_nvs_t nvs;
    memset(&nvs, 0, sizeof(nvs));
    mock_set_u8(&nvs, Z1_STOCK_IMPORT_MARKER_KEY, 1);
    mock_set_u16(&nvs, "rotation", 180);
    mock_set_u16(&nvs, "asicvoltage", 780);
    mock_set_str(&nvs, "wifissid", "KeepMe");

    assert(z1_stock_rotation_fix_run(&mock_ops, &nvs));
    assert(find_kv(&nvs, "rotation", false)->u16 == 0);
    assert(find_kv(&nvs, Z1_STOCK_ROT_FIX_MARKER_KEY, false)->u8 == 1);
    assert(find_kv(&nvs, "asicvoltage", false)->u16 == 780);
    assert(strcmp(find_kv(&nvs, "wifissid", false)->str, "KeepMe") == 0);

    /* Later user choice of 180 must stick. */
    mock_set_u16(&nvs, "rotation", 180);
    assert(z1_stock_rotation_fix_run(&mock_ops, &nvs));
    assert(find_kv(&nvs, "rotation", false)->u16 == 180);
}

static void test_rotation_fix_leaves_other_values(void)
{
    mock_nvs_t nvs;
    memset(&nvs, 0, sizeof(nvs));
    mock_set_u8(&nvs, Z1_STOCK_IMPORT_MARKER_KEY, 1);
    mock_set_u16(&nvs, "rotation", 90);
    assert(z1_stock_rotation_fix_run(&mock_ops, &nvs));
    assert(find_kv(&nvs, "rotation", false)->u16 == 90);

    mock_nvs_t fresh;
    memset(&fresh, 0, sizeof(fresh));
    mock_set_u16(&fresh, "rotation", 180);
    assert(z1_stock_rotation_fix_run(&mock_ops, &fresh));
    assert(find_kv(&fresh, "rotation", false)->u16 == 180);
    assert(find_kv(&fresh, Z1_STOCK_ROT_FIX_MARKER_KEY, false)->u8 == 1);
}

static void test_fresh_import_marks_rotation_fix_done(void)
{
    mock_nvs_t nvs;
    memset(&nvs, 0, sizeof(nvs));
    const char *json = "{\"flipscreen\":0,\"stratumurl\":\"pool.example.org\"}";
    seed_blob(&nvs, Z1_STOCK_IMPORT_JSON_KEY, json, strlen(json));
    size_t imported = 0;
    assert(z1_stock_import_run(&mock_ops, &nvs, &imported) == Z1_STOCK_IMPORT_OK);
    assert(find_kv(&nvs, "rotation", false)->u16 == 180);
    assert(find_kv(&nvs, Z1_STOCK_ROT_FIX_MARKER_KEY, false)->u8 == 1);
    assert(z1_stock_rotation_fix_run(&mock_ops, &nvs));
    assert(find_kv(&nvs, "rotation", false)->u16 == 180);
}

static void test_stock_defaults_once(void)
{
    mock_nvs_t nvs;
    memset(&nvs, 0, sizeof(nvs));
    mock_set_u8(&nvs, Z1_BENCH_RESET_MARKER_KEY, 1);
    mock_set_u16(&nvs, "asicvoltage", 700);
    mock_set_str(&nvs, "asicfrequency_f", "700");
    mock_set_u8(&nvs, "autofanspeed", 1);
    mock_set_str(&nvs, "wifissid", "KeepMe");

    assert(z1_stock_defaults_run(&mock_ops, &nvs));
    assert(find_kv(&nvs, "asicvoltage", false)->u16 == 700);
    assert(strcmp(find_kv(&nvs, "asicfrequency_f", false)->str, "700") == 0);
    assert(find_kv(&nvs, "asicfrequency", false) == NULL);
    assert(find_kv(&nvs, "autofanspeed", false)->type == KV_U16);
    assert(find_kv(&nvs, "autofanspeed", false)->u16 == 0);
    assert(find_kv(&nvs, "manualfanspeed", false)->u16 == 100);
    assert(find_kv(&nvs, "minfanspeed", false)->u16 == 80);
    assert(strcmp(find_kv(&nvs, "wifissid", false)->str, "KeepMe") == 0);

    mock_set_u16(&nvs, "asicvoltage", 820);
    assert(z1_bench_reset_run(&mock_ops, &nvs));
    assert(z1_stock_defaults_run(&mock_ops, &nvs));
    assert(find_kv(&nvs, "asicvoltage", false)->u16 == 820);
}

static void test_pending_migrations_preserve_user_settings(void)
{
    mock_nvs_t nvs;
    memset(&nvs, 0, sizeof(nvs));
    const char *json = "{\"asicvoltage\":880,\"asicfrequency\":850}";
    seed_blob(&nvs, Z1_STOCK_IMPORT_JSON_KEY, json, strlen(json));
    mock_set_u16(&nvs, "asicvoltage", 850);
    mock_set_str(&nvs, "asicfrequency_f", "800");
    mock_set_u16(&nvs, "asicfrequency", 800);

    for (int boot = 0; boot < 2; boot++) {
        size_t imported = 0;
        z1_stock_import_result_t res = z1_stock_import_run(&mock_ops, &nvs, &imported);
        assert(res == (boot == 0 ? Z1_STOCK_IMPORT_OK : Z1_STOCK_IMPORT_ALREADY_DONE));
        assert(z1_bench_reset_run(&mock_ops, &nvs));
        assert(z1_stock_defaults_run(&mock_ops, &nvs));
        assert(find_kv(&nvs, "asicvoltage", false)->u16 == 850);
        assert(strcmp(find_kv(&nvs, "asicfrequency_f", false)->str, "800") == 0);
        assert(find_kv(&nvs, "asicfrequency", false)->u16 == 800);
    }
}

int main(void)
{
    test_pending_migrations_preserve_user_settings();
    test_full_import_and_idempotency();
    test_absent_json_cfg_is_harmless();
    test_invalid_json_does_not_set_marker();
    test_partial_json_without_wifi_preserves_existing_wifi();
    test_rotation_mapping();
    test_rotation_fix_corrects_stored_180_once();
    test_rotation_fix_leaves_other_values();
    test_fresh_import_marks_rotation_fix_done();
    test_stock_defaults_once();
    printf("PASS: z1_stock_import host tests\n");
    return 0;
}
