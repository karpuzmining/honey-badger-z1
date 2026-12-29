#include "bm1746.h"

#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "global_state.h"
#include "serial.h"
#include "bm1746_tmp451.h"
#include "esp_timer.h"
#include "freertos/semphr.h"
#include <stdio.h>

static const char * TAG = "bm1746";
static const char * s_init_failure = NULL;

const char * BM1746_last_init_failure(void)
{
    return s_init_failure;
}

static bm1746_stream_parser_t s_parser;
static bool s_parser_ready = false;
#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
static uint32_t s_reg_1c_value = BM1746_BAUD_SLOW_REG;
static int s_current_baud = BM1746_BAUD_SLOW;
#endif

typedef struct {
    bool chip_id_seen;
    bool target_reg_seen;
    uint8_t target_reg;
    uint32_t target_val;
} bm1746_probe_ctx_t;

static void ensure_parser_init(void)
{
    if (!s_parser_ready) {
        bm1746_stream_parser_init(&s_parser);
        s_parser_ready = true;
    }
}

static void on_probe_short_resp(const bm1746_short_resp_t * resp, void * ctx)
{
    bm1746_probe_ctx_t * p = (bm1746_probe_ctx_t *)ctx;
    if (p == NULL || resp == NULL) {
        return;
    }
    if (resp->reg == BM1746_REG_CHIP_ID && ((resp->value >> 16) & 0xFFFFu) == BM1746_CHIP_ID_VALUE) {
        p->chip_id_seen = true;
    }
    if (resp->reg == p->target_reg) {
        p->target_reg_seen = true;
        p->target_val = resp->value;
    }
}

#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
static bool bm1746_tx_write_reg(bool broadcast, uint8_t chip_addr, uint8_t reg, uint32_t value)
{
    uint8_t frame[BM1746_WRITE_REG_LEN];
    bm1746_build_write_reg(frame, broadcast, chip_addr, reg, value);
    return SERIAL_send(frame, (int)sizeof(frame), true) >= 0;
}
#endif

static bool bm1746_tx_read_reg(bool broadcast, uint8_t chip_addr, uint8_t reg)
{
    uint8_t frame[BM1746_SHORT_CMD_LEN];
    bm1746_build_read_reg(frame, broadcast, chip_addr, reg);
    return SERIAL_send(frame, (int)sizeof(frame), true) >= 0;
}

static uint8_t s_last_probe_rx[64];
static int s_last_probe_rx_len = 0;
static int s_last_probe_baud = 0;

static SemaphoreHandle_t s_uart_mutex = NULL;
static volatile bool s_uart_reserved = false;

static void uart_mutex_ensure(void)
{
    if (s_uart_mutex == NULL) {
        s_uart_mutex = xSemaphoreCreateMutex();
    }
}

void BM1746_uart_reserve(void)
{
    uart_mutex_ensure();
    s_uart_reserved = true;
    if (s_uart_mutex != NULL) {
        (void)xSemaphoreTake(s_uart_mutex, portMAX_DELAY);
    }
    /* Drop anything the runtime poller left unread before probing. */
    SERIAL_clear_buffer();
    bm1746_stream_parser_init(&s_parser);
    s_parser_ready = true;
}

void BM1746_uart_release(void)
{
    s_uart_reserved = false;
    if (s_uart_mutex != NULL) {
        (void)xSemaphoreGive(s_uart_mutex);
    }
}

bool BM1746_uart_is_reserved(void)
{
    return s_uart_reserved;
}

static void log_hex_bytes(const char * prefix, const uint8_t * buf, int len)
{
    char hex[3 * 64 + 1];
    int n = len;
    if (n > 64) {
        n = 64;
    }
    if (n < 0) {
        n = 0;
    }
    for (int i = 0; i < n; i++) {
        snprintf(hex + (i * 3), 4, "%02X ", buf[i]);
    }
    if (n == 0) {
        hex[0] = '\0';
    } else {
        hex[n * 3 - 1] = '\0';
    }
    ESP_LOGE(TAG, "%s (%d bytes): %s", prefix, len, n > 0 ? hex : "<none>");
}

static void log_last_probe_rx(const char * why)
{
    char prefix[96];
    snprintf(prefix, sizeof(prefix), "%s at %d baud, raw chip-ID reply", why, s_last_probe_baud);
    log_hex_bytes(prefix, s_last_probe_rx, s_last_probe_rx_len);
}

static bool bm1746_probe_reg(bool broadcast, uint8_t chip_addr, uint8_t reg,
                             uint16_t timeout_ms, bm1746_probe_ctx_t * out_ctx)
{
    ensure_parser_init();
    memset(out_ctx, 0, sizeof(*out_ctx));
    out_ctx->target_reg = reg;
    s_last_probe_rx_len = 0;

    SERIAL_clear_buffer();
    if (!bm1746_tx_read_reg(broadcast, chip_addr, reg)) {
        return false;
    }

    uint8_t rx_buf[64];
    int received = SERIAL_rx(rx_buf, (uint16_t)sizeof(rx_buf), timeout_ms);
    if (received <= 0) {
        s_last_probe_rx_len = 0;
        return false;
    }
    s_last_probe_rx_len = received > (int)sizeof(s_last_probe_rx) ? (int)sizeof(s_last_probe_rx) : received;
    memcpy(s_last_probe_rx, rx_buf, (size_t)s_last_probe_rx_len);

    bm1746_stream_parser_feed(&s_parser, rx_buf, (size_t)received, on_probe_short_resp, NULL, out_ctx);
    return out_ctx->target_reg_seen || out_ctx->chip_id_seen;
}

#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
static bool bm1746_detect_and_switch_baud(void)
{
    bm1746_probe_ctx_t probe;
    s_reg_1c_value = BM1746_BAUD_SLOW_REG;
    s_current_baud = BM1746_BAUD_SLOW;
    (void)SERIAL_set_baud(BM1746_BAUD_SLOW);

    s_last_probe_baud = BM1746_BAUD_SLOW;
    bool seen_slow = bm1746_probe_reg(true, 0x00u, BM1746_REG_CHIP_ID, 300u, &probe) && probe.chip_id_seen;
    if (seen_slow) {
        ESP_LOGI(TAG, "BM1746 detected at %d baud, switching to %d baud (bt8d=0)",
                 BM1746_BAUD_SLOW, BM1746_BAUD_FAST);
        if (bm1746_tx_write_reg(false, 0x00u, BM1746_REG_MISC_BAUD, BM1746_BAUD_FAST_REG)) {
            vTaskDelay(pdMS_TO_TICKS(10));
            if (SERIAL_set_baud(BM1746_BAUD_FAST) == ESP_OK) {
                if (bm1746_probe_reg(true, 0x00u, BM1746_REG_CHIP_ID, 300u, &probe) && probe.chip_id_seen) {
                    s_reg_1c_value = BM1746_BAUD_FAST_REG;
                    s_current_baud = BM1746_BAUD_FAST;
                    return true;
                }
            }
            ESP_LOGW(TAG, "BM1746 fast baud probe failed, restoring %d baud", BM1746_BAUD_SLOW);
            (void)bm1746_tx_write_reg(false, 0x00u, BM1746_REG_MISC_BAUD, BM1746_BAUD_SLOW_REG);
            vTaskDelay(pdMS_TO_TICKS(10));
            (void)SERIAL_set_baud(BM1746_BAUD_SLOW);
        }
        return true;
    }

    /* Probe fast baud in case the chip stayed at bt8d=0 across a soft reset */
    if (SERIAL_set_baud(BM1746_BAUD_FAST) == ESP_OK) {
        s_last_probe_baud = BM1746_BAUD_FAST;
        if (bm1746_probe_reg(true, 0x00u, BM1746_REG_CHIP_ID, 300u, &probe) && probe.chip_id_seen) {
            ESP_LOGI(TAG, "BM1746 already responding at %d baud", BM1746_BAUD_FAST);
            s_reg_1c_value = BM1746_BAUD_FAST_REG;
            s_current_baud = BM1746_BAUD_FAST;
            return true;
        }
    }

    (void)SERIAL_set_baud(BM1746_BAUD_SLOW);
    return false;
}

static bool bm1746_program_pll(uint16_t mhz)
{
    uint32_t target_reg = 0;
    if (!bm1746_pll_reg_for_freq(mhz, &target_reg)) {
        ESP_LOGE(TAG, "%u MHz out of BM1746 PLL range [%u, %u]",
                 (unsigned)mhz, (unsigned)BM1746_PLL_MIN_MHZ, (unsigned)BM1746_PLL_MAX_MHZ);
        return false;
    }

    for (int attempt = 1; attempt <= 3; attempt++) {
        if (!bm1746_tx_write_reg(true, 0x00u, BM1746_REG_PLL, target_reg)) {
            continue;
        }
        vTaskDelay(pdMS_TO_TICKS(20));

        bm1746_probe_ctx_t rb;
        if (bm1746_probe_reg(true, 0x00u, BM1746_REG_PLL, 200u, &rb) && rb.target_reg_seen) {
            /* Stock firmware ignores bit 31 when verifying reg 0x0C readback */
            if ((rb.target_val & 0x7FFFFFFFu) == (target_reg & 0x7FFFFFFFu)) {
                uint32_t timeout = bm1746_core_timeout_for_freq(mhz);
                (void)bm1746_tx_write_reg(true, 0x00u, BM1746_REG_CORE_TIMEOUT, timeout);
                ESP_LOGI(TAG, "BM1746 PLL locked at %u MHz (reg=0x%08lX, timeout=%lu)",
                         (unsigned)mhz, (unsigned long)target_reg, (unsigned long)timeout);
                return true;
            }
            ESP_LOGW(TAG, "BM1746 PLL readback mismatch try %d/3: got 0x%08lX expected 0x%08lX",
                     attempt, (unsigned long)rb.target_val, (unsigned long)target_reg);
        }
    }

    return false;
}
#endif /* CONFIG_HONEY_BADGER_Z1_ENABLE_MINING */

uint8_t BM1746_init(GlobalState * GLOBAL_STATE)
{
    s_init_failure = NULL;
    BM1746_tmp451_reset_cache();
    ensure_parser_init();
    bm1746_stream_parser_init(&s_parser);

    if (SERIAL_init() != ESP_OK) {
        ESP_LOGE(TAG, "BM1746 UART init failed");
        s_init_failure = "BM1746 UART init failed";
        return 0;
    }
    /* Chip returns to 115200 after reset; detect_and_switch_baud raises it again. */
    (void)SERIAL_set_baud(BM1746_BAUD_SLOW);

#ifndef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    (void)GLOBAL_STATE;
    bm1746_probe_ctx_t probe;
    if (!bm1746_probe_reg(true, 0x00u, BM1746_REG_CHIP_ID, 300u, &probe)) {
        ESP_LOGW(TAG, "No BM1746 chip-ID response at %d. ASIC reset stays asserted and mining stays off.",
                 BM1746_BAUD_SLOW);
        s_last_probe_baud = BM1746_BAUD_SLOW;
        log_last_probe_rx("BM1746 probe failed");
        return 0;
    }

    if (probe.chip_id_seen) {
        ESP_LOGI(TAG, "BM1746 chip ID 0x%04X detected; CONFIG_HONEY_BADGER_Z1_ENABLE_MINING is off so mining stays disabled",
                 BM1746_CHIP_ID_VALUE);
    } else {
        ESP_LOGW(TAG, "BM1746 UART replied (reg 0x%02X = 0x%08lX), not 0x1746; mining stays off",
                 probe.target_reg, (unsigned long)probe.target_val);
    }
    return 0;
#else
    uint16_t target_mhz = BM1746_OBSERVED_DEFAULT_FREQUENCY_MHZ;
    if (GLOBAL_STATE != NULL && GLOBAL_STATE->POWER_MANAGEMENT_MODULE.frequency_value > 0.0f) {
        target_mhz = (uint16_t)GLOBAL_STATE->POWER_MANAGEMENT_MODULE.frequency_value;
    }

    uint32_t pll_check = 0;
    if (!bm1746_pll_reg_for_freq(target_mhz, &pll_check)) {
        ESP_LOGE(TAG, "%u MHz not in BM1746 PLL range, reject init", (unsigned)target_mhz);
        s_init_failure = "BM1746 frequency not supported";
        return 0;
    }

    if (!bm1746_detect_and_switch_baud()) {
        ESP_LOGE(TAG, "BM1746 chip ID 0x1746 not detected at slow or fast baud");
        log_last_probe_rx("BM1746 detect failed");
        s_init_failure = "BM1746 not detected";
        return 0;
    }

    uint8_t cmd[BM1746_SHORT_CMD_LEN];
    vTaskDelay(pdMS_TO_TICKS(5));
    bm1746_build_chain_inactive(cmd);
    (void)SERIAL_send(cmd, (int)sizeof(cmd), true);

    vTaskDelay(pdMS_TO_TICKS(5));
    bm1746_build_set_address(cmd, 0x00u);
    (void)SERIAL_send(cmd, (int)sizeof(cmd), true);

    vTaskDelay(pdMS_TO_TICKS(10));
    bm1746_probe_ctx_t probe;
    if (!bm1746_probe_reg(true, 0x00u, BM1746_REG_CHIP_ID, 300u, &probe) || !probe.chip_id_seen) {
        ESP_LOGE(TAG, "BM1746 did not respond to chip-ID read after address assignment");
        log_last_probe_rx("BM1746 chip-ID after address assignment failed");
        s_init_failure = "BM1746 not detected";
        return 0;
    }

    (void)bm1746_tx_write_reg(true, 0x00u, BM1746_REG_CORE_TIMEOUT, 0x00014820u);
    vTaskDelay(pdMS_TO_TICKS(10));
    (void)bm1746_tx_write_reg(true, 0x00u, BM1746_REG_ANALOG_MUX, 0u);
    vTaskDelay(pdMS_TO_TICKS(10));
    (void)bm1746_tx_write_reg(true, 0x00u, BM1746_REG_TICKET_MASK, 16u);
    vTaskDelay(pdMS_TO_TICKS(10));

    if (!bm1746_program_pll(target_mhz)) {
        ESP_LOGE(TAG, "BM1746 PLL programming failed");
        s_init_failure = "BM1746 PLL init failed";
        return 0;
    }

    uint32_t post_pll_1c = s_reg_1c_value | BM1746_BAUD_POST_PLL_OR_MASK;
    (void)bm1746_tx_write_reg(false, 0x00u, BM1746_REG_MISC_BAUD, post_pll_1c);
    vTaskDelay(pdMS_TO_TICKS(5));

    uint32_t i2c_init = bm1746_pack_i2c_misc_ctrl(BM1746_TMP451_I2C_ADDR, 9u, true, 4u);
    (void)bm1746_tx_write_reg(false, 0x00u, BM1746_REG_I2C_CTRL, i2c_init);
    vTaskDelay(pdMS_TO_TICKS(5));

    (void)bm1746_tx_write_reg(true, 0x00u, BM1746_REG_HASH_COUNTING, 0u);
    vTaskDelay(pdMS_TO_TICKS(10));

    ESP_LOGI(TAG, "BM1746 initialized at %u MHz (%d baud)", (unsigned)target_mhz, s_current_baud);
    return 1;
#endif
}

bool BM1746_send_zcash_header(uint8_t job_id, const uint8_t header140[BM1746_WORK_HEADER_LEN])
{
    if (header140 == NULL || s_uart_reserved) {
        return false;
    }
#ifndef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    (void)job_id;
    ESP_LOGW(TAG, "BM1746_send_zcash_header blocked: CONFIG_HONEY_BADGER_Z1_ENABLE_MINING is off");
    return false;
#else
    uint8_t pkt[BM1746_WORK_PACKET_LEN];
    bm1746_build_work_packet(pkt, job_id, header140);
    return SERIAL_send(pkt, (int)sizeof(pkt), false) >= 0;
#endif
}

typedef struct {
    bool have_high;
    uint8_t high;
    bool valid;
    float temp_c;
    int64_t updated_us;
} bm1746_tmp451_channel_t;

static bm1746_tmp451_channel_t s_tmp451_remote;
static bm1746_tmp451_channel_t s_tmp451_local;
/*
 * Stock init writes TMP451 config 0x09 = 0x04, which sets RANGE.
 * Always decode as extended (raw - 64). A config readback is logged only;
 * a zero or stale reply must not switch conversion to standard range.
 */
static volatile uint8_t s_tmp451_config = 0xFFu;
static volatile bool s_tmp451_config_seen = false;
static uint32_t s_tmp451_log_count = 0;
static volatile bool s_tmp451_remote_open = false;
static volatile uint8_t s_tmp451_pending_reg = 0xFFu;

#define BM1746_TMP451_STALE_US 10000000LL

static void tmp451_store(bm1746_tmp451_channel_t * ch, uint8_t high, uint8_t low)
{
    ch->temp_c = bm1746_tmp451_convert(high, low, true);
    ch->valid = true;
    ch->updated_us = esp_timer_get_time();
}

static void on_runtime_short_resp(const bm1746_short_resp_t * resp, void * ctx)
{
    (void)ctx;
    if (resp == NULL || resp->reg != BM1746_REG_I2C_CTRL) {
        return;
    }
    uint8_t pending = s_tmp451_pending_reg;
    uint8_t data = 0;
    if (pending == 0xFFu || !bm1746_tmp451_decode_reply(resp->value, pending, &data)) {
        return;
    }
    s_tmp451_pending_reg = 0xFFu;

    switch (pending) {
    case BM1746_TMP451_REG_CONFIG:
        s_tmp451_config = data;
        s_tmp451_config_seen = true;
        if (s_tmp451_log_count < 6u) {
            ESP_LOGI(TAG, "TMP451 config reply 0x%08lX data=0x%02X range_bit=%u",
                     (unsigned long)resp->value, data, (unsigned)((data & BM1746_TMP451_CONFIG_RANGE_BIT) != 0u));
        } else {
            ESP_LOGD(TAG, "TMP451 config reply 0x%08lX data=0x%02X range_bit=%u",
                     (unsigned long)resp->value, data, (unsigned)((data & BM1746_TMP451_CONFIG_RANGE_BIT) != 0u));
        }
        if ((data & BM1746_TMP451_CONFIG_RANGE_BIT) == 0u) {
            ESP_LOGW(TAG, "TMP451 config readback 0x%02X lacks RANGE bit; still decoding as extended (raw - 64)", data);
        }
        break;
    case BM1746_TMP451_REG_STATUS:
        s_tmp451_remote_open = (data & BM1746_TMP451_STATUS_OPEN_BIT) != 0u;
        break;
    case BM1746_TMP451_REG_REMOTE_HI:
        s_tmp451_remote.high = data;
        s_tmp451_remote.have_high = true;
        break;
    case BM1746_TMP451_REG_REMOTE_LO:
        if (s_tmp451_remote.have_high) {
            tmp451_store(&s_tmp451_remote, s_tmp451_remote.high, data);
            {
                float ext = bm1746_tmp451_convert(s_tmp451_remote.high, data, true);
                float std = bm1746_tmp451_convert(s_tmp451_remote.high, data, false);
                if (s_tmp451_log_count < 6u) {
                    ESP_LOGI(TAG, "TMP451 remote reply 0x%08lX hi=0x%02X lo=0x%02X extended=%.4fC standard=%.4fC config=%s0x%02X",
                             (unsigned long)resp->value, s_tmp451_remote.high, data, ext, std,
                             s_tmp451_config_seen ? "" : "unread/", s_tmp451_config);
                } else {
                    ESP_LOGD(TAG, "TMP451 remote reply 0x%08lX hi=0x%02X lo=0x%02X extended=%.4fC standard=%.4fC",
                             (unsigned long)resp->value, s_tmp451_remote.high, data, ext, std);
                }
                s_tmp451_log_count++;
            }
        }
        break;
    case BM1746_TMP451_REG_LOCAL_HI:
        s_tmp451_local.high = data;
        s_tmp451_local.have_high = true;
        break;
    case BM1746_TMP451_REG_LOCAL_LO:
        if (s_tmp451_local.have_high) {
            tmp451_store(&s_tmp451_local, s_tmp451_local.high, data);
            {
                float ext = bm1746_tmp451_convert(s_tmp451_local.high, data, true);
                float std = bm1746_tmp451_convert(s_tmp451_local.high, data, false);
                if (s_tmp451_log_count < 6u) {
                    ESP_LOGI(TAG, "TMP451 local reply 0x%08lX hi=0x%02X lo=0x%02X extended=%.4fC standard=%.4fC config=%s0x%02X",
                             (unsigned long)resp->value, s_tmp451_local.high, data, ext, std,
                             s_tmp451_config_seen ? "" : "unread/", s_tmp451_config);
                } else {
                    ESP_LOGD(TAG, "TMP451 local reply 0x%08lX hi=0x%02X lo=0x%02X extended=%.4fC standard=%.4fC",
                             (unsigned long)resp->value, s_tmp451_local.high, data, ext, std);
                }
                s_tmp451_log_count++;
            }
        }
        break;
    default:
        break;
    }
}

size_t BM1746_poll_rx(bm1746_solution_cb_t on_solution, void * ctx, uint16_t timeout_ms)
{
    if (s_uart_reserved) {
        return 0;
    }
    uart_mutex_ensure();
    if (s_uart_mutex != NULL && xSemaphoreTake(s_uart_mutex, 0) != pdTRUE) {
        return 0;
    }
    if (s_uart_reserved) {
        if (s_uart_mutex != NULL) {
            (void)xSemaphoreGive(s_uart_mutex);
        }
        return 0;
    }
    ensure_parser_init();
    uint8_t rx_buf[256];
    int received = SERIAL_rx(rx_buf, (uint16_t)sizeof(rx_buf), timeout_ms);
    if (received <= 0) {
        if (s_uart_mutex != NULL) {
            (void)xSemaphoreGive(s_uart_mutex);
        }
        return 0;
    }
    if (received > 0) {
        bm1746_stream_parser_feed(&s_parser, rx_buf, (size_t)received, on_runtime_short_resp, on_solution, ctx);
    }
    if (s_uart_mutex != NULL) {
        (void)xSemaphoreGive(s_uart_mutex);
    }
    return received > 0 ? (size_t)received : 0u;
}

bool BM1746_request_tmp451_read(uint8_t tmp_reg)
{
#ifndef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    (void)tmp_reg;
    return false;
#else
    if (s_uart_reserved) {
        return false;
    }
    uint32_t req = bm1746_pack_i2c_misc_ctrl(BM1746_TMP451_I2C_ADDR, tmp_reg, false, 0u);
    s_tmp451_pending_reg = tmp_reg;
    if (!bm1746_tx_write_reg(false, 0x00u, BM1746_REG_I2C_CTRL, req)) {
        s_tmp451_pending_reg = 0xFFu;
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    return bm1746_tx_read_reg(false, 0x00u, BM1746_REG_I2C_CTRL);
#endif
}

static float tmp451_channel_temp(const bm1746_tmp451_channel_t * ch)
{
    if (!ch->valid) {
        return -1.0f;
    }
    if ((esp_timer_get_time() - ch->updated_us) > BM1746_TMP451_STALE_US) {
        return -1.0f;
    }
    return ch->temp_c;
}

/* Remote diode temperature (stock ASIC temperature, object offset 76). */
float BM1746_get_cached_chip_temp(void)
{
    if (s_tmp451_remote_open) {
        return -1.0f;
    }
    return tmp451_channel_temp(&s_tmp451_remote);
}

/* Local TMP451 temperature (stock object offset 80). Not a second ASIC. */
float BM1746_get_cached_board_temp(void)
{
    return tmp451_channel_temp(&s_tmp451_local);
}

void BM1746_tmp451_reset_cache(void)
{
    s_tmp451_config = 0xFFu;
    s_tmp451_config_seen = false;
    s_tmp451_log_count = 0;
    s_tmp451_remote.valid = false;
    s_tmp451_remote.have_high = false;
    s_tmp451_local.valid = false;
    s_tmp451_local.have_high = false;
    s_tmp451_remote_open = false;
    s_tmp451_pending_reg = 0xFFu;
}

void BM1746_send_work(GlobalState * GLOBAL_STATE, const asic_job_t * next_job)
{
    (void)GLOBAL_STATE;
    (void)next_job;
    /* SHA-256 asic_job_t does not carry a 140-byte Zcash Equihash header; use BM1746_send_zcash_header(). */
    ESP_LOGW(TAG, "BM1746_send_work ignored: use BM1746_send_zcash_header() for 140-byte Equihash headers");
}

void BM1746_set_version_mask(uint32_t version_mask)
{
    (void)version_mask;
}

int BM1746_set_max_baud(void)
{
#ifndef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    ESP_LOGW(TAG, "BM1746 stays at %d until CONFIG_HONEY_BADGER_Z1_ENABLE_MINING is enabled", BM1746_BAUD_SLOW);
    return 0;
#else
    return s_current_baud;
#endif
}

float BM1746_send_hash_frequency(float frequency)
{
#ifndef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    ESP_LOGW(TAG, "BM1746 PLL write is disabled (requested %.2f MHz)", frequency);
    return frequency;
#else
    uint16_t mhz = (uint16_t)(frequency + 0.5f);
    if (bm1746_program_pll(mhz)) {
        return (float)mhz;
    }
    return 0.0f;
#endif
}

task_result * BM1746_process_work(GlobalState * GLOBAL_STATE)
{
    (void)GLOBAL_STATE;
    return NULL;
}

void BM1746_read_registers(GlobalState * GLOBAL_STATE)
{
    (void)GLOBAL_STATE;
}

void BM1746_set_difficulty(uint8_t difficulty_power)
{
    (void)difficulty_power;
}
