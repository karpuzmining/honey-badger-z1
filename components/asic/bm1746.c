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
#include "esp_heap_caps.h"
#include "freertos/idf_additions.h"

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
/* Lock order when both are needed: s_uart_mutex, then s_rx_mutex. */
static SemaphoreHandle_t s_rx_mutex = NULL;
static SemaphoreHandle_t s_tmp_mutex = NULL;
static SemaphoreHandle_t s_tmp_reply = NULL;
static volatile bool s_rx_dedicated = false;
static uint32_t s_rx_exclusive_waiters = 0;
static uint32_t s_rx_cycles = 0;
static bool s_rx_processing = false;
static portMUX_TYPE s_rx_flags_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_work_enabled = false;
static volatile uint32_t s_init_generation = 0;

void BM1746_set_work_enabled(bool enabled)
{
    s_work_enabled = enabled;
}

bool BM1746_work_enabled(void)
{
    return s_work_enabled;
}

uint32_t BM1746_init_generation(void)
{
    return s_init_generation;
}
static volatile bool s_uart_reserved = false;

static void lock_take(SemaphoreHandle_t m)
{
    if (m != NULL) {
        (void)xSemaphoreTake(m, portMAX_DELAY);
    }
}

static void lock_give(SemaphoreHandle_t m)
{
    if (m != NULL) {
        (void)xSemaphoreGive(m);
    }
}

static void uart_mutex_ensure(void)
{
    if (s_rx_mutex == NULL) {
        s_rx_mutex = xSemaphoreCreateMutex();
    }
    if (s_tmp_mutex == NULL) {
        s_tmp_mutex = xSemaphoreCreateMutex();
    }
    if (s_tmp_reply == NULL) {
        s_tmp_reply = xSemaphoreCreateBinary();
    }
    if (s_uart_mutex == NULL) {
        s_uart_mutex = xSemaphoreCreateMutex();
    }
}

static void rx_pause(void)
{
    portENTER_CRITICAL(&s_rx_flags_mux);
    s_rx_exclusive_waiters++;
    portEXIT_CRITICAL(&s_rx_flags_mux);
    lock_take(s_rx_mutex);
    portENTER_CRITICAL(&s_rx_flags_mux);
    s_rx_exclusive_waiters--;
    portEXIT_CRITICAL(&s_rx_flags_mux);
    SERIAL_get_uart_stats(NULL);
}

static void parser_reset(void)
{
    if (s_parser_ready) {
        bm1746_stream_parser_reset(&s_parser);
    } else {
        bm1746_stream_parser_init(&s_parser);
        s_parser_ready = true;
    }
}

void BM1746_uart_reserve(void)
{
    uart_mutex_ensure();
    s_uart_reserved = true;
    lock_take(s_uart_mutex);
    rx_pause();
    /* Drop anything the runtime receiver left unread before probing. */
    SERIAL_clear_buffer();
    parser_reset();
}

void BM1746_uart_release(void)
{
    s_uart_reserved = false;
    lock_give(s_rx_mutex);
    lock_give(s_uart_mutex);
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
    s_work_enabled = false;
    s_init_generation++;
    BM1746_tmp451_reset_cache();
    uart_mutex_ensure();
    parser_reset();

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

    uint16_t start_mhz = target_mhz < 400u ? target_mhz : 400u;
    if (!bm1746_program_pll(start_mhz)) {
        ESP_LOGE(TAG, "BM1746 PLL programming failed");
        s_init_failure = "BM1746 PLL init failed";
        return 0;
    }

    uint32_t post_pll_1c = s_reg_1c_value | BM1746_BAUD_POST_PLL_OR_MASK;
    (void)bm1746_tx_write_reg(false, 0x00u, BM1746_REG_MISC_BAUD, post_pll_1c);
    vTaskDelay(pdMS_TO_TICKS(5));

    uint32_t i2c_init = bm1746_pack_i2c_misc_ctrl(BM1746_TMP451_I2C_ADDR, 9u, true, 4u);
    (void)bm1746_tx_write_reg(false, 0x00u, BM1746_REG_I2C_CTRL, i2c_init);
    vTaskDelay(pdMS_TO_TICKS(50));

    (void)bm1746_tx_write_reg(true, 0x00u, BM1746_REG_HASH_COUNTING, 0u);
    vTaskDelay(pdMS_TO_TICKS(10));

    ESP_LOGI(TAG, "BM1746 initialized at %u MHz (%d baud); work held until ASIC temperature is valid", (unsigned)start_mhz, s_current_baud);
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
    if (!s_work_enabled) {
        return false;
    }
    uart_mutex_ensure();
    if (s_uart_mutex == NULL || xSemaphoreTake(s_uart_mutex, pdMS_TO_TICKS(100)) != pdTRUE) {
        return false;
    }
    bool sent = false;
    if (s_work_enabled && !s_uart_reserved) {
        float temp_c = BM1746_get_cached_chip_temp();
        if (temp_c >= 1.0f && temp_c <= 75.0f) {
            uint8_t pkt[BM1746_WORK_PACKET_LEN];
            bm1746_build_work_packet(pkt, job_id, header140);
            sent = SERIAL_send(pkt, (int)sizeof(pkt), false) >= 0;
        }
    }
    xSemaphoreGive(s_uart_mutex);
    return sent;
#endif
}

typedef struct {
    bool have_high;
    uint8_t high;
    uint32_t high_reply;
    bool valid;
    float temp_c;
    int64_t updated_us;
    bm1746_tmp451_filter_t filter;
} bm1746_tmp451_channel_t;

static volatile bool s_temperature_poller_active = false;
static bm1746_tmp451_channel_t s_tmp451_remote;
static bm1746_tmp451_channel_t s_tmp451_local;
/*
 * Stock init writes TMP451 config 0x09 = 0x04, which sets RANGE.
 * Always decode as extended (raw - 64). A config readback is logged only;
 * a zero or stale reply must not switch conversion to standard range.
 */
static volatile uint8_t s_tmp451_config = 0xFFu;
static volatile bool s_tmp451_config_seen = false;
static uint32_t s_tmp451_read_count = 0;
static volatile bool s_tmp451_remote_open = false;

#define BM1746_TMP451_STALE_US 10000000LL
#define BM1746_TMP451_INFO_READS 20u
#define BM1746_TMP451_SETTLE_MS     20u /* stock readreg 0x4207a418 delays 20 ms */
#define BM1746_TMP451_BUSY_RETRY_MS 35u
#define BM1746_TMP451_READ_ATTEMPTS 6u
#define BM1746_TMP451_REPLY_WAIT_MS 80u

/* Synchronous TMP451 transaction state (stock readreg 0x4207a418). */
static bool s_tmp451_sync_active = false;
static bool s_tmp451_sync_waiting = false;
static uint8_t s_tmp451_sync_reg = 0xFFu;
static bool s_tmp451_sync_got = false;
static bool s_tmp451_sync_busy = false;
#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
static bm1746_solution_cb_t s_runtime_solution_cb = NULL;
static void * s_runtime_solution_ctx = NULL;
#endif

static bool tmp451_log_info(void)
{
    return s_tmp451_read_count <= BM1746_TMP451_INFO_READS;
}

static void tmp451_store(bm1746_tmp451_channel_t * ch, const char * name, uint8_t high, uint8_t low,
                         uint32_t low_reply)
{
    float sample = bm1746_tmp451_convert(high, low, true);
    int64_t now = esp_timer_get_time();
    float accepted = 0.0f;
    bool ok = bm1746_tmp451_filter_sample(&ch->filter, sample, now, &accepted);
    if (ok) {
        ch->temp_c = accepted;
        ch->valid = true;
        ch->updated_us = now;
    } else {
        /* Implausible for this cycle: report unknown, never an overheat. */
        ch->valid = false;
    }
    if (tmp451_log_info() || !ok) {
        if (ok) {
            ESP_LOGI(TAG, "TMP451 %s hi_reply=0x%08lX lo_reply=0x%08lX echo=0x%02X hi=0x%02X lo=0x%02X extended=%.4fC accepted",
                     name, (unsigned long)ch->high_reply, (unsigned long)low_reply,
                     (unsigned)((low_reply >> 8) & 0xFFu), high, low, sample);
        } else {
            ESP_LOGI(TAG, "TMP451 %s hi_reply=0x%08lX lo_reply=0x%08lX echo=0x%02X hi=0x%02X lo=0x%02X extended=%.4fC rejected as implausible, unknown this cycle",
                     name, (unsigned long)ch->high_reply, (unsigned long)low_reply,
                     (unsigned)((low_reply >> 8) & 0xFFu), high, low, sample);
        }
    } else {
        ESP_LOGD(TAG, "TMP451 %s hi=0x%02X lo=0x%02X extended=%.4fC", name, high, low, sample);
    }
}

static void tmp451_handle_data(uint8_t pending, uint32_t reply, uint8_t data)
{
    switch (pending) {
    case BM1746_TMP451_REG_CONFIG:
        s_tmp451_config = data;
        s_tmp451_config_seen = true;
        if (tmp451_log_info()) {
            ESP_LOGI(TAG, "TMP451 config reply 0x%08lX echo=0x%02X data=0x%02X range_bit=%u",
                     (unsigned long)reply, (unsigned)((reply >> 8) & 0xFFu), data,
                     (unsigned)((data & BM1746_TMP451_CONFIG_RANGE_BIT) != 0u));
        }
        if ((data & BM1746_TMP451_CONFIG_RANGE_BIT) == 0u) {
            ESP_LOGW(TAG, "TMP451 config readback 0x%02X lacks RANGE bit; still decoding as extended (raw - 64)", data);
        }
        break;
    case BM1746_TMP451_REG_STATUS:
        s_tmp451_remote_open = (data & BM1746_TMP451_STATUS_OPEN_BIT) != 0u;
        if (tmp451_log_info()) {
            ESP_LOGI(TAG, "TMP451 status reply 0x%08lX echo=0x%02X data=0x%02X",
                     (unsigned long)reply, (unsigned)((reply >> 8) & 0xFFu), data);
        }
        break;
    case BM1746_TMP451_REG_REMOTE_HI:
        s_tmp451_remote.high = data;
        s_tmp451_remote.high_reply = reply;
        s_tmp451_remote.have_high = true;
        if (tmp451_log_info()) {
            ESP_LOGI(TAG, "TMP451 remote high reply 0x%08lX echo=0x%02X data=0x%02X",
                     (unsigned long)reply, (unsigned)((reply >> 8) & 0xFFu), data);
        }
        break;
    case BM1746_TMP451_REG_REMOTE_LO:
        if (s_tmp451_remote.have_high) {
            tmp451_store(&s_tmp451_remote, "remote", s_tmp451_remote.high, data, reply);
        }
        s_tmp451_remote.have_high = false;
        break;
    case BM1746_TMP451_REG_LOCAL_HI:
        s_tmp451_local.high = data;
        s_tmp451_local.high_reply = reply;
        s_tmp451_local.have_high = true;
        if (tmp451_log_info()) {
            ESP_LOGI(TAG, "TMP451 local high reply 0x%08lX echo=0x%02X data=0x%02X",
                     (unsigned long)reply, (unsigned)((reply >> 8) & 0xFFu), data);
        }
        break;
    case BM1746_TMP451_REG_LOCAL_LO:
        if (s_tmp451_local.have_high) {
            tmp451_store(&s_tmp451_local, "local", s_tmp451_local.high, data, reply);
        }
        s_tmp451_local.have_high = false;
        break;
    default:
        break;
    }
}

static void format_raw_short_frame(const uint8_t raw[BM1746_SHORT_RESP_LEN], char out[3 * BM1746_SHORT_RESP_LEN])
{
    for (size_t i = 0; i < BM1746_SHORT_RESP_LEN; i++) {
        snprintf(out + (i * 3u), 4u, (i + 1u < BM1746_SHORT_RESP_LEN) ? "%02X " : "%02X", raw[i]);
    }
}

static void on_runtime_short_resp_inner(const bm1746_short_resp_t * resp, void * ctx)
{
    (void)ctx;
    if (resp == NULL || resp->reg != BM1746_REG_I2C_CTRL) {
        return;
    }
    char raw_hex[3 * BM1746_SHORT_RESP_LEN];
    format_raw_short_frame(resp->raw, raw_hex);
    if (!s_tmp451_sync_active || !s_tmp451_sync_waiting) {
        /* Stock clears its reply flag right before sending the register read,
         * so a reply that arrives outside the wait window is stale. */
        ESP_LOGI(TAG, "TMP451 stale reply 0x%08lX raw=[%s] echo=0x%02X data=0x%02X extra=0x%02X dropped",
                 (unsigned long)resp->value, raw_hex, (unsigned)((resp->value >> 8) & 0xFFu),
                 (unsigned)(resp->value & 0xFFu), resp->extra);
        return;
    }
    uint8_t data = 0;
    bm1746_tmp451_reply_status_t st = bm1746_tmp451_check_reply(resp->value, resp->extra, s_tmp451_sync_reg, &data);
    if (st == BM1746_TMP451_REPLY_BUSY) {
        s_tmp451_sync_busy = true;
        if (tmp451_log_info()) {
            ESP_LOGI(TAG, "TMP451 reg 0x%02X bridge busy reply 0x%08lX raw=[%s]; will retry read",
                     s_tmp451_sync_reg, (unsigned long)resp->value, raw_hex);
        }
        return;
    }
    if (st != BM1746_TMP451_REPLY_OK) {
        ESP_LOGI(TAG, "TMP451 reply 0x%08lX raw=[%s] extra=0x%02X rejected for reg 0x%02X: %s (echo=0x%02X addr=%u)",
                 (unsigned long)resp->value, raw_hex, resp->extra, s_tmp451_sync_reg,
                 bm1746_tmp451_reply_status_str(st), (unsigned)((resp->value >> 8) & 0xFFu),
                 (unsigned)((resp->value >> 17) & 0x7Fu));
        return;
    }
    if (!s_tmp451_sync_got) {
        s_tmp451_sync_got = true;
        if (tmp451_log_info()) {
            ESP_LOGI(TAG, "TMP451 reg 0x%02X raw=[%s] reply=0x%08lX data=0x%02X",
                     s_tmp451_sync_reg, raw_hex, (unsigned long)resp->value, data);
        }
        tmp451_handle_data(s_tmp451_sync_reg, resp->value, data);
    }
}

static void on_runtime_short_resp(const bm1746_short_resp_t * resp, void * ctx)
{
    lock_take(s_tmp_mutex);
    on_runtime_short_resp_inner(resp, ctx);
    bool done = s_tmp451_sync_got || s_tmp451_sync_busy;
    lock_give(s_tmp_mutex);
    if (s_rx_dedicated && done && s_tmp_reply != NULL) {
        (void)xSemaphoreGive(s_tmp_reply);
    }
}

#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
/* Solutions assembled before the mining loop has registered its callback are
 * held here and delivered on the next BM1746_poll_rx call. */
#define BM1746_PENDING_SOLUTION_MAX 2u
static bm1746_solution_t s_pending_solutions[BM1746_PENDING_SOLUTION_MAX];
static uint8_t s_pending_solution_count = 0;
static uint32_t s_solutions_dropped_no_cb = 0;

static void tmp451_forward_solution(const bm1746_solution_t * sol, void * ctx)
{
    (void)ctx;
    if (sol == NULL) {
        return;
    }
    if (s_runtime_solution_cb != NULL) {
        s_runtime_solution_cb(sol, s_runtime_solution_ctx);
        return;
    }
    if (s_pending_solution_count < BM1746_PENDING_SOLUTION_MAX) {
        s_pending_solutions[s_pending_solution_count++] = *sol;
    } else {
        s_solutions_dropped_no_cb++;
    }
}

static void flush_pending_solutions(void)
{
    if (s_runtime_solution_cb == NULL || s_pending_solution_count == 0u) {
        return;
    }
    uint8_t n = s_pending_solution_count;
    s_pending_solution_count = 0;
    for (uint8_t i = 0; i < n; i++) {
        s_runtime_solution_cb(&s_pending_solutions[i], s_runtime_solution_ctx);
    }
}

#define BM1746_RX_TASK_PRIORITY 18
#define BM1746_MINING_CORE      1

static bm1746_solution_cb_t s_dedicated_cb = NULL;
static void * s_dedicated_ctx = NULL;

static void dedicated_solution(const bm1746_solution_t * sol, void * ctx)
{
    (void)ctx;
    if (s_dedicated_cb != NULL) {
        s_dedicated_cb(sol, s_dedicated_ctx);
    } else {
        s_solutions_dropped_no_cb++;
    }
}

static void bm1746_rx_task(void * arg)
{
    (void)arg;
    static uint8_t rx_buf[512];
    for (;;) {
        bool pause_requested;
        portENTER_CRITICAL(&s_rx_flags_mux);
        pause_requested = s_rx_exclusive_waiters != 0u;
        portEXIT_CRITICAL(&s_rx_flags_mux);
        if (pause_requested || s_uart_reserved) {
            vTaskDelay(1);
            continue;
        }
        lock_take(s_rx_mutex);
        if (s_uart_reserved || !SERIAL_is_initialized()) {
            lock_give(s_rx_mutex);
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }
        SERIAL_get_uart_stats(NULL);
        /* uart_read_bytes() waits for the requested length or the timeout.
         * Wait for one byte, then take only the bytes already buffered. */
        int received = SERIAL_rx(rx_buf, 1u, 2u);
        if (received > 0) {
            portENTER_CRITICAL(&s_rx_flags_mux);
            s_rx_processing = true;
            portEXIT_CRITICAL(&s_rx_flags_mux);
            size_t available = SERIAL_rx_available();
            if (available > sizeof(rx_buf) - 1u) {
                available = sizeof(rx_buf) - 1u;
            }
            if (available > 0u) {
                int more = SERIAL_rx(rx_buf + 1, (uint16_t)available, 0u);
                if (more > 0) {
                    received += more;
                }
            }
            bm1746_stream_parser_feed(&s_parser, rx_buf, (size_t)received,
                                      on_runtime_short_resp, dedicated_solution, NULL);
        }
        portENTER_CRITICAL(&s_rx_flags_mux);
        s_rx_processing = false;
        s_rx_cycles++;
        portEXIT_CRITICAL(&s_rx_flags_mux);
        lock_give(s_rx_mutex);
        if (received < 0) {
            vTaskDelay(1);
        }
    }
}

bool BM1746_rx_start(void)
{
    uart_mutex_ensure();
    if (s_uart_mutex == NULL || s_rx_mutex == NULL || s_tmp_mutex == NULL || s_tmp_reply == NULL) {
        return false;
    }
    lock_take(s_uart_mutex);
    rx_pause();
    bool ok = s_rx_dedicated;
    if (!ok) {
        ensure_parser_init();
        s_runtime_solution_cb = NULL;
        s_runtime_solution_ctx = NULL;
        s_solutions_dropped_no_cb += s_pending_solution_count;
        s_pending_solution_count = 0;
        /* Factory prefers internal RAM for the receive task. */
        if (xTaskCreatePinnedToCoreWithCaps(bm1746_rx_task, "bm1746_rx", 8192, NULL,
                                            BM1746_RX_TASK_PRIORITY, NULL, BM1746_MINING_CORE,
                                            MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) == pdPASS ||
            xTaskCreatePinnedToCoreWithCaps(bm1746_rx_task, "bm1746_rx", 8192, NULL,
                                            BM1746_RX_TASK_PRIORITY, NULL, BM1746_MINING_CORE,
                                            MALLOC_CAP_SPIRAM) == pdPASS) {
            s_rx_dedicated = true;
            ok = true;
        }
    }
    lock_give(s_rx_mutex);
    lock_give(s_uart_mutex);
    return ok;
}

void BM1746_rx_bind(bm1746_solution_cb_t on_solution, void * ctx)
{
    uart_mutex_ensure();
    lock_take(s_rx_mutex);
    s_dedicated_cb = on_solution;
    s_dedicated_ctx = ctx;
    lock_give(s_rx_mutex);
}

static uint32_t rx_cycles(void)
{
    portENTER_CRITICAL(&s_rx_flags_mux);
    uint32_t c = s_rx_cycles;
    portEXIT_CRITICAL(&s_rx_flags_mux);
    return c;
}

/* Read and parse whatever is already buffered. Solutions are forwarded. */
static void tmp451_drain_rx(void)
{
    if (s_rx_dedicated) {
        /* Let the receive task finish processing bytes that arrived before
         * this transaction. Replies outside the wait window are discarded. */
        lock_take(s_tmp_mutex);
        s_tmp451_sync_waiting = false;
        lock_give(s_tmp_mutex);
        /* The receiver may hold a chunk that it has read but not yet parsed. */
        portENTER_CRITICAL(&s_rx_flags_mux);
        bool pending = s_rx_processing;
        portEXIT_CRITICAL(&s_rx_flags_mux);
        if (pending || SERIAL_rx_available() > 0u) {
            uint32_t start = rx_cycles();
            int64_t deadline = esp_timer_get_time() + 10000LL;
            while ((uint32_t)(rx_cycles() - start) < 2u && esp_timer_get_time() < deadline) {
                vTaskDelay(1);
            }
        }
        return;
    }
    uint8_t rx_buf[256];
    for (int i = 0; i < 8; i++) {
        int received = SERIAL_rx(rx_buf, (uint16_t)sizeof(rx_buf), 0u);
        if (received <= 0) {
            return;
        }
        bm1746_stream_parser_feed(&s_parser, rx_buf, (size_t)received, on_runtime_short_resp,
                                  tmp451_forward_solution, NULL);
        if (received < (int)sizeof(rx_buf)) {
            return;
        }
    }
}

/* Wait for the I2C bridge settle time while still draining and parsing RX,
 * so solution fragments that arrive during the wait reach the reassembler. */
static void tmp451_settle_with_rx(uint16_t settle_ms)
{
    int64_t deadline = esp_timer_get_time() + (int64_t)settle_ms * 1000;
    for (;;) {
        tmp451_drain_rx();
        int64_t left_us = deadline - esp_timer_get_time();
        if (left_us <= 0) {
            return;
        }
        vTaskDelay(1);
    }
}

/* Wait for the reply to the outstanding register 0x20 read. */
static bool tmp451_wait_reply(uint16_t timeout_ms)
{
    if (s_rx_dedicated) {
        int64_t end = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
        for (;;) {
            lock_take(s_tmp_mutex);
            bool got = s_tmp451_sync_got;
            bool busy = s_tmp451_sync_busy;
            lock_give(s_tmp_mutex);
            if (got || busy) {
                return got;
            }
            int64_t left = end - esp_timer_get_time();
            if (left <= 0) {
                return false;
            }
            uint32_t ms = (uint32_t)(left / 1000) + 1u;
            (void)xSemaphoreTake(s_tmp_reply, pdMS_TO_TICKS(ms));
        }
    }
    uint8_t rx_buf[256];
    int64_t deadline = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    while (!s_tmp451_sync_got && !s_tmp451_sync_busy) {
        int64_t left_us = deadline - esp_timer_get_time();
        if (left_us <= 0) {
            break;
        }
        uint16_t slice_ms = (uint16_t)(left_us / 1000) + 1u;
        if (slice_ms > 10u) {
            slice_ms = 10u;
        }
        int received = SERIAL_rx(rx_buf, (uint16_t)sizeof(rx_buf), slice_ms);
        if (received > 0) {
            bm1746_stream_parser_feed(&s_parser, rx_buf, (size_t)received, on_runtime_short_resp,
                                      tmp451_forward_solution, NULL);
        }
    }
    return s_tmp451_sync_got;
}

#endif

size_t BM1746_poll_rx(bm1746_solution_cb_t on_solution, void * ctx, uint16_t timeout_ms)
{
    if (s_uart_reserved || s_rx_dedicated) {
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
#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    if (on_solution != NULL) {
        s_runtime_solution_cb = on_solution;
        s_runtime_solution_ctx = ctx;
    }
    flush_pending_solutions();
#endif
    ensure_parser_init();
    uint8_t rx_buf[256];
    int received = SERIAL_rx(rx_buf, (uint16_t)sizeof(rx_buf), timeout_ms);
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
    uart_mutex_ensure();
    if (s_uart_mutex != NULL && xSemaphoreTake(s_uart_mutex, pdMS_TO_TICKS(100)) != pdTRUE) {
        return false;
    }
    lock_take(s_tmp_mutex);
    s_tmp451_read_count++;
    s_tmp451_sync_active = true;
    s_tmp451_sync_waiting = false;
    s_tmp451_sync_reg = tmp_reg;
    lock_give(s_tmp_mutex);
    if (!s_rx_dedicated) {
        ensure_parser_init();
    }

    /* Drop replies left over from earlier transactions, keeping solutions. */
    tmp451_drain_rx();

    uint32_t req = bm1746_pack_i2c_misc_ctrl(BM1746_TMP451_I2C_ADDR, tmp_reg, false, 0u);
    bool ok = false;
    if (bm1746_tx_write_reg(false, 0x00u, BM1746_REG_I2C_CTRL, req)) {
        tmp451_settle_with_rx(BM1746_TMP451_SETTLE_MS);
        for (uint32_t attempt = 0; attempt < BM1746_TMP451_READ_ATTEMPTS && !ok; attempt++) {
            /* Stock clears the reply flag after the settle delay, before the read. */
            lock_take(s_tmp_mutex);
            s_tmp451_sync_waiting = false;
            lock_give(s_tmp_mutex);
            tmp451_drain_rx();
            lock_take(s_tmp_mutex);
            s_tmp451_sync_got = false;
            s_tmp451_sync_busy = false;
            s_tmp451_sync_waiting = true;
            lock_give(s_tmp_mutex);
            if (!bm1746_tx_read_reg(false, 0x00u, BM1746_REG_I2C_CTRL)) {
                lock_take(s_tmp_mutex);
                s_tmp451_sync_waiting = false;
                lock_give(s_tmp_mutex);
                break;
            }
            ok = tmp451_wait_reply(BM1746_TMP451_REPLY_WAIT_MS);
            lock_take(s_tmp_mutex);
            s_tmp451_sync_waiting = false;
            bool busy = s_tmp451_sync_busy;
            lock_give(s_tmp_mutex);
            if (!ok) {
                if (busy) {
                    tmp451_settle_with_rx(BM1746_TMP451_BUSY_RETRY_MS);
                } else {
                    ESP_LOGI(TAG, "TMP451 read of reg 0x%02X attempt %lu got no matching reply",
                             tmp_reg, (unsigned long)(attempt + 1u));
                }
            }
        }
        if (!ok && s_tmp451_sync_busy) {
            ESP_LOGW(TAG, "TMP451 read of reg 0x%02X stayed busy after %u attempts",
                     tmp_reg, (unsigned)BM1746_TMP451_READ_ATTEMPTS);
        }
    }
    lock_take(s_tmp_mutex);
    s_tmp451_sync_active = false;
    s_tmp451_sync_waiting = false;
    lock_give(s_tmp_mutex);
    if (s_uart_mutex != NULL) {
        (void)xSemaphoreGive(s_uart_mutex);
    }
    return ok;
#endif
}

void BM1746_set_temperature_poller_active(bool active)
{
    s_temperature_poller_active = active;
}

/* Read temperature even while no pool session is connected. One register per
 * call keeps the power management loop responsive. */
void BM1746_poll_temperature_fallback(void)
{
    static uint8_t step = 0;
    static int64_t last_us = 0;
    static const uint8_t seq[] = {
        BM1746_TMP451_REG_CONFIG,
        BM1746_TMP451_REG_STATUS,
        BM1746_TMP451_REG_REMOTE_HI,
        BM1746_TMP451_REG_REMOTE_LO,
        BM1746_TMP451_REG_LOCAL_HI,
        BM1746_TMP451_REG_LOCAL_LO,
    };
    if (s_temperature_poller_active) {
        step = 0;
        return;
    }
    int64_t now = esp_timer_get_time();
    int64_t gap = step == 0 ? (s_work_enabled ? 5000000LL : 1000000LL) : 60000LL;
    if (now - last_us < gap || s_uart_reserved) {
        return;
    }
    (void)BM1746_request_tmp451_read(seq[step]);
    step = (uint8_t)((step + 1u) % (uint8_t)sizeof(seq));
    last_us = esp_timer_get_time();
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
    s_tmp451_read_count = 0;
    bm1746_tmp451_filter_reset(&s_tmp451_remote.filter);
    bm1746_tmp451_filter_reset(&s_tmp451_local.filter);
    s_tmp451_remote.valid = false;
    s_tmp451_remote.have_high = false;
    s_tmp451_local.valid = false;
    s_tmp451_local.have_high = false;
    s_tmp451_remote_open = false;
}

void BM1746_get_parser_stats(bm1746_parser_stats_t * out, uint32_t * dropped_no_cb)
{
    bool locked = s_rx_mutex != NULL &&
                  xTaskGetCurrentTaskHandle() != xSemaphoreGetMutexHolder(s_rx_mutex) &&
                  xSemaphoreTake(s_rx_mutex, pdMS_TO_TICKS(20)) == pdTRUE;
    if (out != NULL) {
        *out = s_parser.stats;
    }
#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    if (dropped_no_cb != NULL) {
        *dropped_no_cb = s_solutions_dropped_no_cb;
    }
#else
    if (dropped_no_cb != NULL) {
        *dropped_no_cb = 0;
    }
#endif
    if (locked) {
        lock_give(s_rx_mutex);
    }
}

void BM1746_get_uart_stats(serial_uart_stats_t * out)
{
    SERIAL_get_uart_stats(out);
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
    uart_mutex_ensure();
    if (s_uart_reserved || s_uart_mutex == NULL ||
        xSemaphoreTake(s_uart_mutex, pdMS_TO_TICKS(300)) != pdTRUE) {
        return -1.0f; /* UART busy; retry on a later cycle. */
    }
    rx_pause();
    bool ok = !s_uart_reserved && bm1746_program_pll(mhz);
    lock_give(s_rx_mutex);
    xSemaphoreGive(s_uart_mutex);
    return ok ? (float)mhz : 0.0f;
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

#ifndef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
bool BM1746_rx_start(void)
{
    return false;
}
void BM1746_rx_bind(bm1746_solution_cb_t on_solution, void * ctx)
{
    (void)on_solution;
    (void)ctx;
}
#endif
