#ifndef MAIN_Z1_STOCK_IMPORT_H
#define MAIN_Z1_STOCK_IMPORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define Z1_STOCK_IMPORT_MARKER_KEY      "hb_migrated"
#define Z1_STOCK_ROT_FIX_MARKER_KEY     "hb_rot_fix"
#define Z1_STOCK_DEFAULTS_MARKER_KEY    "hb_stock_880"
#define Z1_STOCK_DEFAULT_VOLTAGE_MV     880u
#define Z1_STOCK_DEFAULT_FREQ_MHZ       850u
#define Z1_BENCH_RESET_MARKER_KEY       "hb_bench_reset"
#define Z1_BENCH_RESET_VOLTAGE_MV       700u
#define Z1_BENCH_RESET_FREQ_MHZ         700u
#define Z1_STOCK_IMPORT_JSON_KEY        "json_cfg"
#define Z1_STOCK_IMPORT_MAX_BLOB_BYTES  16384u

#define Z1_STOCK_IMPORT_SAFE_VOLTAGE_MV 780u
#define Z1_STOCK_IMPORT_SAFE_FREQ_MHZ   800u

#define Z1_STOCK_STR_MAX                256u
#define Z1_STOCK_SSID_MAX               33u
#define Z1_STOCK_PASS_MAX               64u
#define Z1_STOCK_HOST_MAX               33u
#define Z1_STOCK_SWARM_MAX              512u

typedef struct {
    bool has_url;
    char url[Z1_STOCK_STR_MAX];
    bool has_port;
    uint16_t port;
    bool has_user;
    char user[Z1_STOCK_STR_MAX];
    bool has_pass;
    char pass[Z1_STOCK_STR_MAX];
    bool has_diff;
    uint16_t diff;
    bool has_enonce_sub;
    bool enonce_sub;
    bool has_tls;
    uint16_t tls;
    bool has_sv2_auth_pk;
    char sv2_auth_pk[Z1_STOCK_STR_MAX];
} z1_stock_pool_t;

typedef struct {
    bool has_ssid;
    char ssid[Z1_STOCK_SSID_MAX];
    bool has_wifi_pass;
    char wifi_pass[Z1_STOCK_PASS_MAX];
    bool has_hostname;
    char hostname[Z1_STOCK_HOST_MAX];

    z1_stock_pool_t primary_pool;
    z1_stock_pool_t fallback_pool;

    bool has_auto_fan;
    bool auto_fan;
    bool has_manual_fan_speed;
    uint16_t manual_fan_speed;
    bool has_temp_target;
    uint16_t temp_target;
    bool has_invert_screen;
    bool invert_screen;
    bool has_flip_screen;
    bool flip_screen;
    bool has_swarm_config;
    char swarm_config[Z1_STOCK_SWARM_MAX];
    bool has_best_diff;
    uint64_t best_diff;
} z1_stock_config_t;

typedef enum {
    Z1_STOCK_IMPORT_OK = 0,
    Z1_STOCK_IMPORT_ALREADY_DONE,
    Z1_STOCK_IMPORT_NO_STOCK_CFG,
    Z1_STOCK_IMPORT_PARSE_ERROR,
    Z1_STOCK_IMPORT_IO_ERROR,
} z1_stock_import_result_t;

typedef struct {
    bool (*get_u8)(void *ctx, const char *key, uint8_t *out);
    bool (*get_u16)(void *ctx, const char *key, uint16_t *out);
    bool (*set_u8)(void *ctx, const char *key, uint8_t val);
    bool (*set_u16)(void *ctx, const char *key, uint16_t val);
    bool (*set_u64)(void *ctx, const char *key, uint64_t val);
    bool (*set_str)(void *ctx, const char *key, const char *val);
    /* If out_buf is NULL, writes required blob size to *inout_len and returns true if present. */
    bool (*get_blob)(void *ctx, const char *key, void *out_buf, size_t *inout_len);
    bool (*commit)(void *ctx);
} z1_stock_nvs_ops_t;

bool z1_stock_import_parse_json(const char *json, size_t len, z1_stock_config_t *out);

bool z1_stock_import_format_pool_json(const z1_stock_pool_t *pool, char *out, size_t out_size);

z1_stock_import_result_t z1_stock_import_run(const z1_stock_nvs_ops_t *ops,
                                             void *ctx,
                                             size_t *out_imported_count);

/* Stock flipscreen=1 is the upright orientation on the Z1 Mini panel, which is
 * our base orientation (rotation 0). flipscreen=0 is the 180 degree flip. */
uint16_t z1_stock_rotation_from_flip(bool flip_screen);

/* One-time correction for devices migrated by the earlier import, which stored
 * rotation 180 for stock flipscreen=1. Only a stored 180 is rewritten to 0;
 * other values are left alone. Runs once, then sets hb_rot_fix. */
bool z1_stock_rotation_fix_run(const z1_stock_nvs_ops_t *ops, void *ctx);

/* One-time bench reset to 700 mV / 700 MHz, auto fan, overheat cleared.
 * Runs once per device, guarded by hb_bench_reset; user changes stick after. */
bool z1_bench_reset_run(const z1_stock_nvs_ops_t *ops, void *ctx);

/* One-time migration to the operating point observed on the stock device:
 * 880 mV, 850 MHz, fan manually fixed at 100%. Later user changes persist. */
bool z1_stock_defaults_run(const z1_stock_nvs_ops_t *ops, void *ctx);

#ifdef __cplusplus
}
#endif

#endif // MAIN_Z1_STOCK_IMPORT_H
