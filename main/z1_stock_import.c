#include "z1_stock_import.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *p;
    const char *end;
} json_cursor_t;

static void skip_ws(json_cursor_t *c)
{
    while (c->p < c->end && (*c->p == ' ' || *c->p == '\t' || *c->p == '\r' || *c->p == '\n')) {
        c->p++;
    }
}

static int hex_val(char ch)
{
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
    if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
    return -1;
}

static bool parse_json_string(json_cursor_t *c, char *out, size_t out_size)
{
    if (c->p >= c->end || *c->p != '"') {
        return false;
    }
    c->p++;

    size_t w = 0;
    while (c->p < c->end) {
        unsigned char ch = (unsigned char)*c->p++;
        if (ch == '"') {
            if (out && out_size > 0) {
                out[w] = '\0';
            }
            return true;
        }
        if (ch < 0x20) {
            return false;
        }
        if (ch == '\\') {
            if (c->p >= c->end) {
                return false;
            }
            char esc = *c->p++;
            char decoded = 0;
            switch (esc) {
                case '"':  decoded = '"';  break;
                case '\\': decoded = '\\'; break;
                case '/':  decoded = '/';  break;
                case 'b':  decoded = '\b'; break;
                case 'f':  decoded = '\f'; break;
                case 'n':  decoded = '\n'; break;
                case 'r':  decoded = '\r'; break;
                case 't':  decoded = '\t'; break;
                case 'u': {
                    if (c->end - c->p < 4) {
                        return false;
                    }
                    int h0 = hex_val(c->p[0]);
                    int h1 = hex_val(c->p[1]);
                    int h2 = hex_val(c->p[2]);
                    int h3 = hex_val(c->p[3]);
                    if (h0 < 0 || h1 < 0 || h2 < 0 || h3 < 0) {
                        return false;
                    }
                    c->p += 4;
                    unsigned int cp = (unsigned int)((h0 << 12) | (h1 << 8) | (h2 << 4) | h3);
                    decoded = (cp > 0 && cp < 0x80) ? (char)cp : '?';
                    break;
                }
                default:
                    return false;
            }
            if (out && out_size > 0 && w + 1 < out_size) {
                out[w++] = decoded;
            }
        } else {
            if (out && out_size > 0 && w + 1 < out_size) {
                out[w++] = (char)ch;
            }
        }
    }
    return false;
}

static bool skip_json_value(json_cursor_t *c, int depth)
{
    if (depth > 16) {
        return false;
    }
    skip_ws(c);
    if (c->p >= c->end) {
        return false;
    }

    char ch = *c->p;
    if (ch == '"') {
        return parse_json_string(c, NULL, 0);
    }
    if (ch == '{') {
        c->p++;
        skip_ws(c);
        if (c->p < c->end && *c->p == '}') {
            c->p++;
            return true;
        }
        while (c->p < c->end) {
            skip_ws(c);
            if (!parse_json_string(c, NULL, 0)) return false;
            skip_ws(c);
            if (c->p >= c->end || *c->p != ':') return false;
            c->p++;
            if (!skip_json_value(c, depth + 1)) return false;
            skip_ws(c);
            if (c->p >= c->end) return false;
            if (*c->p == '}') {
                c->p++;
                return true;
            }
            if (*c->p != ',') return false;
            c->p++;
        }
        return false;
    }
    if (ch == '[') {
        c->p++;
        skip_ws(c);
        if (c->p < c->end && *c->p == ']') {
            c->p++;
            return true;
        }
        while (c->p < c->end) {
            if (!skip_json_value(c, depth + 1)) return false;
            skip_ws(c);
            if (c->p >= c->end) return false;
            if (*c->p == ']') {
                c->p++;
                return true;
            }
            if (*c->p != ',') return false;
            c->p++;
        }
        return false;
    }
    if (c->end - c->p >= 4 && memcmp(c->p, "true", 4) == 0) {
        c->p += 4;
        return true;
    }
    if (c->end - c->p >= 5 && memcmp(c->p, "false", 5) == 0) {
        c->p += 5;
        return true;
    }
    if (c->end - c->p >= 4 && memcmp(c->p, "null", 4) == 0) {
        c->p += 4;
        return true;
    }
    if (ch == '-' || (ch >= '0' && ch <= '9')) {
        if (*c->p == '-') c->p++;
        if (c->p >= c->end || !isdigit((unsigned char)*c->p)) return false;
        while (c->p < c->end && isdigit((unsigned char)*c->p)) c->p++;
        if (c->p < c->end && *c->p == '.') {
            c->p++;
            if (c->p >= c->end || !isdigit((unsigned char)*c->p)) return false;
            while (c->p < c->end && isdigit((unsigned char)*c->p)) c->p++;
        }
        if (c->p < c->end && (*c->p == 'e' || *c->p == 'E')) {
            c->p++;
            if (c->p < c->end && (*c->p == '+' || *c->p == '-')) c->p++;
            if (c->p >= c->end || !isdigit((unsigned char)*c->p)) return false;
            while (c->p < c->end && isdigit((unsigned char)*c->p)) c->p++;
        }
        return true;
    }
    return false;
}

typedef enum {
    JVAL_NONE = 0,
    JVAL_STRING,
    JVAL_NUMBER,
    JVAL_BOOL,
    JVAL_NULL,
    JVAL_OTHER,
} jval_kind_t;

typedef struct {
    jval_kind_t kind;
    char str[Z1_STOCK_SWARM_MAX];
    double num;
    uint64_t u64;
    bool u64_valid;
    bool b;
} jval_t;

static bool parse_json_scalar_or_skip(json_cursor_t *c, jval_t *val)
{
    memset(val, 0, sizeof(*val));
    skip_ws(c);
    if (c->p >= c->end) {
        return false;
    }

    char ch = *c->p;
    if (ch == '"') {
        if (!parse_json_string(c, val->str, sizeof(val->str))) {
            return false;
        }
        val->kind = JVAL_STRING;
        return true;
    }
    if (c->end - c->p >= 4 && memcmp(c->p, "true", 4) == 0) {
        c->p += 4;
        val->kind = JVAL_BOOL;
        val->b = true;
        return true;
    }
    if (c->end - c->p >= 5 && memcmp(c->p, "false", 5) == 0) {
        c->p += 5;
        val->kind = JVAL_BOOL;
        val->b = false;
        return true;
    }
    if (c->end - c->p >= 4 && memcmp(c->p, "null", 4) == 0) {
        c->p += 4;
        val->kind = JVAL_NULL;
        return true;
    }
    if (ch == '-' || (ch >= '0' && ch <= '9')) {
        const char *start = c->p;
        if (!skip_json_value(c, 0)) {
            return false;
        }
        size_t nlen = (size_t)(c->p - start);
        if (nlen == 0 || nlen >= 64) {
            return false;
        }
        char nbuf[64];
        memcpy(nbuf, start, nlen);
        nbuf[nlen] = '\0';

        char *endp = NULL;
        val->num = strtod(nbuf, &endp);
        if (endp == nbuf) {
            return false;
        }
        if (nbuf[0] != '-' && strchr(nbuf, '.') == NULL &&
            strchr(nbuf, 'e') == NULL && strchr(nbuf, 'E') == NULL) {
            char *uend = NULL;
            unsigned long long uv = strtoull(nbuf, &uend, 10);
            if (uend != nbuf && *uend == '\0') {
                val->u64 = (uint64_t)uv;
                val->u64_valid = true;
            }
        }
        val->kind = JVAL_NUMBER;
        return true;
    }
    if (ch == '{' || ch == '[') {
        if (!skip_json_value(c, 0)) {
            return false;
        }
        val->kind = JVAL_OTHER;
        return true;
    }
    return false;
}

static bool jval_to_u16(const jval_t *v, uint16_t *out)
{
    if (v->kind == JVAL_NUMBER) {
        if (v->num < 0.0 || v->num > (double)UINT16_MAX) {
            return false;
        }
        *out = (uint16_t)(v->num + 0.5);
        return true;
    }
    if (v->kind == JVAL_STRING && v->str[0] != '\0') {
        char *endp = NULL;
        unsigned long parsed = strtoul(v->str, &endp, 10);
        if (endp != v->str && *endp == '\0' && parsed <= UINT16_MAX) {
            *out = (uint16_t)parsed;
            return true;
        }
    }
    if (v->kind == JVAL_BOOL) {
        *out = v->b ? 1u : 0u;
        return true;
    }
    return false;
}

static bool jval_to_bool(const jval_t *v, bool *out)
{
    if (v->kind == JVAL_BOOL) {
        *out = v->b;
        return true;
    }
    if (v->kind == JVAL_NUMBER) {
        *out = (v->num != 0.0);
        return true;
    }
    return false;
}

static void copy_str_field(char *dst, size_t dst_size, const char *src)
{
    if (!dst || dst_size == 0) return;
    if (!src) {
        dst[0] = '\0';
        return;
    }
    size_t n = strlen(src);
    if (n >= dst_size) {
        n = dst_size - 1;
    }
    memcpy(dst, src, n);
    dst[n] = '\0';
}

bool z1_stock_import_parse_json(const char *json, size_t len, z1_stock_config_t *out)
{
    if (!json || len == 0 || !out) {
        return false;
    }
    memset(out, 0, sizeof(*out));

    /* Trim trailing NUL bytes if stored in blob */
    while (len > 0 && json[len - 1] == '\0') {
        len--;
    }
    if (len == 0) {
        return false;
    }

    json_cursor_t c = { .p = json, .end = json + len };
    skip_ws(&c);
    if (c.p >= c.end || *c.p != '{') {
        return false;
    }
    c.p++;
    skip_ws(&c);

    if (c.p < c.end && *c.p == '}') {
        c.p++;
        skip_ws(&c);
        return c.p == c.end;
    }

    while (c.p < c.end) {
        char key[64];
        skip_ws(&c);
        if (!parse_json_string(&c, key, sizeof(key))) {
            return false;
        }
        skip_ws(&c);
        if (c.p >= c.end || *c.p != ':') {
            return false;
        }
        c.p++;

        jval_t val;
        if (!parse_json_scalar_or_skip(&c, &val)) {
            return false;
        }

        if (strcmp(key, "wifissid") == 0 || strcmp(key, "ssid") == 0) {
            if (val.kind == JVAL_STRING && val.str[0] != '\0') {
                copy_str_field(out->ssid, sizeof(out->ssid), val.str);
                out->has_ssid = true;
            }
        } else if (strcmp(key, "wifipass") == 0 || strcmp(key, "wifiPass") == 0) {
            if (val.kind == JVAL_STRING) {
                copy_str_field(out->wifi_pass, sizeof(out->wifi_pass), val.str);
                out->has_wifi_pass = true;
            }
        } else if (strcmp(key, "hostname") == 0) {
            if (val.kind == JVAL_STRING && val.str[0] != '\0') {
                copy_str_field(out->hostname, sizeof(out->hostname), val.str);
                out->has_hostname = true;
            }
        } else if (strcmp(key, "stratumurl") == 0 || strcmp(key, "stratumURL") == 0) {
            if (val.kind == JVAL_STRING && val.str[0] != '\0') {
                copy_str_field(out->primary_pool.url, sizeof(out->primary_pool.url), val.str);
                out->primary_pool.has_url = true;
            }
        } else if (strcmp(key, "stratumport") == 0 || strcmp(key, "stratumPort") == 0) {
            uint16_t port = 0;
            if (jval_to_u16(&val, &port) && port > 0) {
                out->primary_pool.port = port;
                out->primary_pool.has_port = true;
            }
        } else if (strcmp(key, "stratumuser") == 0 || strcmp(key, "stratumUser") == 0) {
            if (val.kind == JVAL_STRING) {
                copy_str_field(out->primary_pool.user, sizeof(out->primary_pool.user), val.str);
                out->primary_pool.has_user = true;
            }
        } else if (strcmp(key, "stratumpass") == 0 || strcmp(key, "stratumPassword") == 0) {
            if (val.kind == JVAL_STRING) {
                copy_str_field(out->primary_pool.pass, sizeof(out->primary_pool.pass), val.str);
                out->primary_pool.has_pass = true;
            }
        } else if (strcmp(key, "stratumdiff") == 0 || strcmp(key, "stratumSuggestedDifficulty") == 0) {
            uint16_t diff = 0;
            if (jval_to_u16(&val, &diff)) {
                out->primary_pool.diff = diff;
                out->primary_pool.has_diff = true;
            }
        } else if (strcmp(key, "stratumesub") == 0 || strcmp(key, "stratumxnsub") == 0 ||
                   strcmp(key, "stratumEnonceSubscribe") == 0) {
            bool b = false;
            if (jval_to_bool(&val, &b)) {
                out->primary_pool.enonce_sub = b;
                out->primary_pool.has_enonce_sub = true;
            }
        } else if (strcmp(key, "stratumtls") == 0 || strcmp(key, "stratumTLS") == 0) {
            uint16_t tls = 0;
            if (jval_to_u16(&val, &tls)) {
                out->primary_pool.tls = tls;
                out->primary_pool.has_tls = true;
            }
        } else if (strcmp(key, "sv2_auth_pk") == 0) {
            if (val.kind == JVAL_STRING) {
                copy_str_field(out->primary_pool.sv2_auth_pk, sizeof(out->primary_pool.sv2_auth_pk), val.str);
                out->primary_pool.has_sv2_auth_pk = true;
            }
        } else if (strcmp(key, "fbstratumurl") == 0 || strcmp(key, "fallbackStratumURL") == 0) {
            if (val.kind == JVAL_STRING && val.str[0] != '\0') {
                copy_str_field(out->fallback_pool.url, sizeof(out->fallback_pool.url), val.str);
                out->fallback_pool.has_url = true;
            }
        } else if (strcmp(key, "fbstratumport") == 0 || strcmp(key, "fallbackStratumPort") == 0) {
            uint16_t port = 0;
            if (jval_to_u16(&val, &port) && port > 0) {
                out->fallback_pool.port = port;
                out->fallback_pool.has_port = true;
            }
        } else if (strcmp(key, "fbstratumuser") == 0 || strcmp(key, "fallbackStratumUser") == 0) {
            if (val.kind == JVAL_STRING) {
                copy_str_field(out->fallback_pool.user, sizeof(out->fallback_pool.user), val.str);
                out->fallback_pool.has_user = true;
            }
        } else if (strcmp(key, "fbstratumpass") == 0 || strcmp(key, "fallbackStratumPassword") == 0) {
            if (val.kind == JVAL_STRING) {
                copy_str_field(out->fallback_pool.pass, sizeof(out->fallback_pool.pass), val.str);
                out->fallback_pool.has_pass = true;
            }
        } else if (strcmp(key, "fbstratumesub") == 0 || strcmp(key, "stratumfbxnsub") == 0 ||
                   strcmp(key, "fallbackStratumEnonceSubscribe") == 0) {
            bool b = false;
            if (jval_to_bool(&val, &b)) {
                out->fallback_pool.enonce_sub = b;
                out->fallback_pool.has_enonce_sub = true;
            }
        } else if (strcmp(key, "fbstratumtls") == 0 || strcmp(key, "fallbackStratumTLS") == 0) {
            uint16_t tls = 0;
            if (jval_to_u16(&val, &tls)) {
                out->fallback_pool.tls = tls;
                out->fallback_pool.has_tls = true;
            }
        } else if (strcmp(key, "fbsv2_authpk") == 0) {
            if (val.kind == JVAL_STRING) {
                copy_str_field(out->fallback_pool.sv2_auth_pk, sizeof(out->fallback_pool.sv2_auth_pk), val.str);
                out->fallback_pool.has_sv2_auth_pk = true;
            }
        } else if (strcmp(key, "autofanspeed") == 0) {
            bool b = false;
            if (jval_to_bool(&val, &b)) {
                out->auto_fan = b;
                out->has_auto_fan = true;
            }
        } else if (strcmp(key, "fanspeed") == 0 || strcmp(key, "fan1speed") == 0 ||
                   strcmp(key, "manualfanspeed") == 0) {
            uint16_t speed = 0;
            if (jval_to_u16(&val, &speed) && speed <= 100u) {
                out->manual_fan_speed = speed;
                out->has_manual_fan_speed = true;
            }
        } else if (strcmp(key, "temptarget") == 0 || strcmp(key, "pid_temp") == 0) {
            uint16_t temp = 0;
            if (jval_to_u16(&val, &temp) && temp >= 35u && temp <= 66u) {
                out->temp_target = temp;
                out->has_temp_target = true;
            }
        } else if (strcmp(key, "invertscreen") == 0) {
            bool b = false;
            if (jval_to_bool(&val, &b)) {
                out->invert_screen = b;
                out->has_invert_screen = true;
            }
        } else if (strcmp(key, "flipscreen") == 0) {
            bool b = false;
            if (jval_to_bool(&val, &b)) {
                out->flip_screen = b;
                out->has_flip_screen = true;
            }
        } else if (strcmp(key, "swarmconfig") == 0) {
            if (val.kind == JVAL_STRING && val.str[0] != '\0') {
                copy_str_field(out->swarm_config, sizeof(out->swarm_config), val.str);
                out->has_swarm_config = true;
            }
        } else if (strcmp(key, "bestdiff") == 0) {
            if (val.kind == JVAL_NUMBER && val.u64_valid && val.u64 > 0) {
                out->best_diff = val.u64;
                out->has_best_diff = true;
            }
        }
        /* Intentionally ignore asicvoltage / asicfrequency from stock json_cfg:
         * first boot always forces safe 780 mV / 800 MHz defaults. */

        skip_ws(&c);
        if (c.p >= c.end) {
            return false;
        }
        if (*c.p == '}') {
            c.p++;
            skip_ws(&c);
            return c.p == c.end;
        }
        if (*c.p != ',') {
            return false;
        }
        c.p++;
    }
    return false;
}

static bool append_raw(char *out, size_t out_size, size_t *pos, const char *s)
{
    size_t slen = strlen(s);
    if (*pos + slen >= out_size) {
        return false;
    }
    memcpy(out + *pos, s, slen);
    *pos += slen;
    out[*pos] = '\0';
    return true;
}

static bool append_json_escaped(char *out, size_t out_size, size_t *pos, const char *s)
{
    if (!append_raw(out, out_size, pos, "\"")) return false;
    for (const unsigned char *p = (const unsigned char *)(s ? s : ""); *p; p++) {
        char esc[8];
        if (*p == '"') {
            if (!append_raw(out, out_size, pos, "\\\"")) return false;
        } else if (*p == '\\') {
            if (!append_raw(out, out_size, pos, "\\\\")) return false;
        } else if (*p == '\n') {
            if (!append_raw(out, out_size, pos, "\\n")) return false;
        } else if (*p == '\r') {
            if (!append_raw(out, out_size, pos, "\\r")) return false;
        } else if (*p == '\t') {
            if (!append_raw(out, out_size, pos, "\\t")) return false;
        } else if (*p < 0x20) {
            snprintf(esc, sizeof(esc), "\\u%04x", (unsigned)*p);
            if (!append_raw(out, out_size, pos, esc)) return false;
        } else {
            if (*pos + 1 >= out_size) return false;
            out[(*pos)++] = (char)*p;
            out[*pos] = '\0';
        }
    }
    return append_raw(out, out_size, pos, "\"");
}

bool z1_stock_import_format_pool_json(const z1_stock_pool_t *pool, char *out, size_t out_size)
{
    if (!pool || !pool->has_url || !out || out_size < 32) {
        return false;
    }

    size_t pos = 0;
    out[0] = '\0';
    char numbuf[128];

    uint16_t port = pool->has_port ? pool->port : 3333u;
    const char *user = pool->has_user ? pool->user : "";
    const char *pass = pool->has_pass ? pool->pass : "x";
    uint16_t diff = pool->has_diff ? pool->diff : 0u;
    bool xnsub = pool->has_enonce_sub ? pool->enonce_sub : false;
    uint16_t tls = pool->has_tls ? pool->tls : 0u;
    const char *sv2pk = pool->has_sv2_auth_pk ? pool->sv2_auth_pk : "";

    if (!append_raw(out, out_size, &pos, "{\"stratumProtocol\":\"v1\",\"stratumURL\":")) return false;
    if (!append_json_escaped(out, out_size, &pos, pool->url)) return false;

    snprintf(numbuf, sizeof(numbuf), ",\"stratumPort\":%u,\"stratumUser\":", (unsigned)port);
    if (!append_raw(out, out_size, &pos, numbuf)) return false;
    if (!append_json_escaped(out, out_size, &pos, user)) return false;

    if (!append_raw(out, out_size, &pos, ",\"stratumPassword\":")) return false;
    if (!append_json_escaped(out, out_size, &pos, pass)) return false;

    snprintf(numbuf, sizeof(numbuf),
             ",\"stratumSuggestedDifficulty\":%u,\"stratumExtranonceSubscribe\":%s,\"stratumTLS\":%u",
             (unsigned)diff, xnsub ? "true" : "false", (unsigned)tls);
    if (!append_raw(out, out_size, &pos, numbuf)) return false;

    if (!append_raw(out, out_size, &pos,
                    ",\"stratumCert\":\"\",\"stratumV2ChannelType\":\"extended\",\"stratumV2AuthorityPubkey\":")) {
        return false;
    }
    if (!append_json_escaped(out, out_size, &pos, sv2pk)) return false;

    if (!append_raw(out, out_size, &pos, ",\"stratumDecodeCoinbase\":true}")) return false;

    return true;
}

z1_stock_import_result_t z1_stock_import_run(const z1_stock_nvs_ops_t *ops,
                                             void *ctx,
                                             size_t *out_imported_count)
{
    if (out_imported_count) {
        *out_imported_count = 0;
    }
    if (!ops || !ops->get_u8 || !ops->set_u8 || !ops->set_u16 ||
        !ops->set_u64 || !ops->set_str || !ops->get_blob || !ops->commit) {
        return Z1_STOCK_IMPORT_IO_ERROR;
    }

    uint8_t migrated = 0;
    if (ops->get_u8(ctx, Z1_STOCK_IMPORT_MARKER_KEY, &migrated) && migrated != 0) {
        return Z1_STOCK_IMPORT_ALREADY_DONE;
    }

    size_t blob_len = 0;
    if (!ops->get_blob(ctx, Z1_STOCK_IMPORT_JSON_KEY, NULL, &blob_len) || blob_len == 0) {
        return Z1_STOCK_IMPORT_NO_STOCK_CFG;
    }
    if (blob_len > Z1_STOCK_IMPORT_MAX_BLOB_BYTES) {
        return Z1_STOCK_IMPORT_PARSE_ERROR;
    }

    char *blob = (char *)malloc(blob_len + 1);
    if (!blob) {
        return Z1_STOCK_IMPORT_IO_ERROR;
    }
    size_t read_len = blob_len;
    if (!ops->get_blob(ctx, Z1_STOCK_IMPORT_JSON_KEY, blob, &read_len)) {
        free(blob);
        return Z1_STOCK_IMPORT_IO_ERROR;
    }
    blob[read_len] = '\0';

    z1_stock_config_t *cfg = (z1_stock_config_t *)calloc(1, sizeof(*cfg));
    if (!cfg) {
        free(blob);
        return Z1_STOCK_IMPORT_IO_ERROR;
    }

    bool ok = z1_stock_import_parse_json(blob, read_len, cfg);
    free(blob);
    if (!ok) {
        free(cfg);
        return Z1_STOCK_IMPORT_PARSE_ERROR;
    }

    size_t imported = 0;

    if (cfg->has_ssid) {
        if (ops->set_str(ctx, "wifissid", cfg->ssid)) imported++;
    }
    if (cfg->has_wifi_pass) {
        if (ops->set_str(ctx, "wifipass", cfg->wifi_pass)) imported++;
    }
    if (cfg->has_hostname) {
        if (ops->set_str(ctx, "hostname", cfg->hostname)) imported++;
    }

    if (cfg->primary_pool.has_url) {
        char *pool_json = (char *)malloc(1536);
        if (pool_json) {
            if (z1_stock_import_format_pool_json(&cfg->primary_pool, pool_json, 1536)) {
                if (ops->set_str(ctx, "pool_1", pool_json)) imported++;
            }
            free(pool_json);
        }
    }

    if (cfg->fallback_pool.has_url) {
        char *pool_json = (char *)malloc(1536);
        if (pool_json) {
            if (z1_stock_import_format_pool_json(&cfg->fallback_pool, pool_json, 1536)) {
                if (ops->set_str(ctx, "pool_2", pool_json)) imported++;
            }
            free(pool_json);
        }
    }

    if (cfg->has_auto_fan) {
        if (ops->set_u16(ctx, "autofanspeed", cfg->auto_fan ? 1u : 0u)) imported++;
    }
    if (cfg->has_manual_fan_speed) {
        if (ops->set_u16(ctx, "manualfanspeed", cfg->manual_fan_speed)) {
            ops->set_u16(ctx, "fanspeed", cfg->manual_fan_speed);
            imported++;
        }
    }
    if (cfg->has_temp_target) {
        if (ops->set_u16(ctx, "temptarget", cfg->temp_target)) imported++;
    }
    if (cfg->has_invert_screen) {
        if (ops->set_u16(ctx, "invertscreen", cfg->invert_screen ? 1u : 0u)) imported++;
    }
    if (cfg->has_flip_screen) {
        if (ops->set_u16(ctx, "rotation", z1_stock_rotation_from_flip(cfg->flip_screen))) imported++;
    }
    if (cfg->has_swarm_config) {
        if (ops->set_str(ctx, "swarmconfig", cfg->swarm_config)) imported++;
    }
    if (cfg->has_best_diff) {
        if (ops->set_u64(ctx, "bestdiff", cfg->best_diff)) imported++;
    }

    free(cfg);

    /* Force safe first-boot voltage (780 mV) and frequency (800 MHz),
     * overriding stock json_cfg values and stale legacy NVS keys. */
    char freq_buf[16];
    snprintf(freq_buf, sizeof(freq_buf), "%u", (unsigned)Z1_STOCK_IMPORT_SAFE_FREQ_MHZ);
    if (!ops->set_u16(ctx, "asicvoltage", Z1_STOCK_IMPORT_SAFE_VOLTAGE_MV) ||
        !ops->set_str(ctx, "asicfrequency_f", freq_buf) ||
        !ops->set_u16(ctx, "asicfrequency", Z1_STOCK_IMPORT_SAFE_FREQ_MHZ)) {
        return Z1_STOCK_IMPORT_IO_ERROR;
    }

    /* The corrected rotation mapping was used, so the one-time rotation fix
     * must not touch this freshly imported value. */
    if (!ops->set_u8(ctx, Z1_STOCK_IMPORT_MARKER_KEY, 1u) ||
        !ops->set_u8(ctx, Z1_STOCK_ROT_FIX_MARKER_KEY, 1u) || !ops->commit(ctx)) {
        return Z1_STOCK_IMPORT_IO_ERROR;
    }

    if (out_imported_count) {
        *out_imported_count = imported;
    }
    return Z1_STOCK_IMPORT_OK;
}

uint16_t z1_stock_rotation_from_flip(bool flip_screen)
{
    return flip_screen ? 0u : 180u;
}

bool z1_stock_rotation_fix_run(const z1_stock_nvs_ops_t *ops, void *ctx)
{
    if (!ops || !ops->get_u8 || !ops->get_u16 || !ops->set_u8 || !ops->set_u16 || !ops->commit) {
        return false;
    }

    uint8_t fixed = 0;
    if (ops->get_u8(ctx, Z1_STOCK_ROT_FIX_MARKER_KEY, &fixed) && fixed != 0) {
        return true;
    }

    uint8_t migrated = 0;
    if (ops->get_u8(ctx, Z1_STOCK_IMPORT_MARKER_KEY, &migrated) && migrated != 0) {
        uint16_t rotation = 0;
        if (ops->get_u16(ctx, "rotation", &rotation) && rotation == 180u) {
            if (!ops->set_u16(ctx, "rotation", 0u)) {
                return false;
            }
        }
    }

    if (!ops->set_u8(ctx, Z1_STOCK_ROT_FIX_MARKER_KEY, 1u)) {
        return false;
    }
    return ops->commit(ctx);
}

bool z1_bench_reset_run(const z1_stock_nvs_ops_t *ops, void *ctx)
{
    if (!ops || !ops->get_u8 || !ops->set_u8 || !ops->set_u16 || !ops->set_str || !ops->commit) {
        return false;
    }

    uint8_t done = 0;
    if (ops->get_u8(ctx, Z1_BENCH_RESET_MARKER_KEY, &done) && done != 0) {
        return true;
    }

    char freq_buf[16];
    snprintf(freq_buf, sizeof(freq_buf), "%u", (unsigned)Z1_BENCH_RESET_FREQ_MHZ);
    if (!ops->set_u16(ctx, "asicvoltage", Z1_BENCH_RESET_VOLTAGE_MV) ||
        !ops->set_str(ctx, "asicfrequency_f", freq_buf) ||
        !ops->set_u16(ctx, "asicfrequency", Z1_BENCH_RESET_FREQ_MHZ) ||
        !ops->set_u16(ctx, "overheat_mode", 0u) ||
        !ops->set_u16(ctx, "autofanspeed", 1u) ||
        !ops->set_u8(ctx, Z1_BENCH_RESET_MARKER_KEY, 1u)) {
        return false;
    }
    return ops->commit(ctx);
}

bool z1_stock_defaults_run(const z1_stock_nvs_ops_t *ops, void *ctx)
{
    if (!ops || !ops->get_u8 || !ops->set_u8 || !ops->set_u16 || !ops->set_str || !ops->commit) {
        return false;
    }
    uint8_t done = 0;
    if (ops->get_u8(ctx, Z1_STOCK_DEFAULTS_MARKER_KEY, &done) && done != 0) {
        return true;
    }
    char freq_buf[16];
    snprintf(freq_buf, sizeof(freq_buf), "%u", (unsigned)Z1_STOCK_DEFAULT_FREQ_MHZ);
    if (!ops->set_u16(ctx, "asicvoltage", Z1_STOCK_DEFAULT_VOLTAGE_MV) ||
        !ops->set_str(ctx, "asicfrequency_f", freq_buf) ||
        !ops->set_u16(ctx, "asicfrequency", Z1_STOCK_DEFAULT_FREQ_MHZ) ||
        !ops->set_u16(ctx, "autofanspeed", 0u) ||
        !ops->set_u16(ctx, "manualfanspeed", 100u) ||
        !ops->set_u16(ctx, "minfanspeed", 80u) ||
        !ops->set_u8(ctx, Z1_BENCH_RESET_MARKER_KEY, 1u) ||
        !ops->commit(ctx)) {
        return false;
    }
    if (!ops->set_u8(ctx, Z1_STOCK_DEFAULTS_MARKER_KEY, 1u)) {
        return false;
    }
    return ops->commit(ctx);
}
