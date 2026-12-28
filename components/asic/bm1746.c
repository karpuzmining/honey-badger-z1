#include "bm1746.h"

#include <string.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "global_state.h"
#include "serial.h"

static const char * TAG = "bm1746";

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

static bool bm1746_probe_reg(bool broadcast, uint8_t chip_addr, uint8_t reg,
                             uint16_t timeout_ms, bm1746_probe_ctx_t * out_ctx)
{
    ensure_parser_init();
    memset(out_ctx, 0, sizeof(*out_ctx));
    out_ctx->target_reg = reg;

    SERIAL_clear_buffer();
    if (!bm1746_tx_read_reg(broadcast, chip_addr, reg)) {
        return false;
    }

    uint8_t rx_buf[64];
    int received = SERIAL_rx(rx_buf, (uint16_t)sizeof(rx_buf), timeout_ms);
    if (received <= 0) {
        return false;
    }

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
    ensure_parser_init();

    if (SERIAL_init() != ESP_OK) {
        ESP_LOGE(TAG, "BM1746 UART init failed");
        return 0;
    }

#ifndef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    (void)GLOBAL_STATE;
    bm1746_probe_ctx_t probe;
    if (!bm1746_probe_reg(true, 0x00u, BM1746_REG_CHIP_ID, 300u, &probe)) {
        ESP_LOGW(TAG, "No BM1746 chip-ID response at %d. ASIC reset stays asserted and mining stays off.",
                 BM1746_BAUD_SLOW);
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
        return 0;
    }

    if (!bm1746_detect_and_switch_baud()) {
        ESP_LOGE(TAG, "BM1746 chip ID 0x1746 not detected at slow or fast baud");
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
    if (header140 == NULL) {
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

static volatile float s_tmp451_remote_c = -1.0f;
static volatile float s_tmp451_local_c = -1.0f;

static void on_runtime_short_resp(const bm1746_short_resp_t * resp, void * ctx)
{
    (void)ctx;
    if (resp == NULL || resp->reg != BM1746_REG_I2C_CTRL) {
        return;
    }
    uint8_t echoed_reg = (uint8_t)((resp->value >> 8) & 0xFFu);
    int8_t temp_c = (int8_t)(resp->value & 0xFFu);
    if (echoed_reg == BM1746_TMP451_REG_REMOTE_TEMP) {
        s_tmp451_remote_c = (float)temp_c;
    } else if (echoed_reg == BM1746_TMP451_REG_LOCAL_TEMP) {
        s_tmp451_local_c = (float)temp_c;
    }
}

size_t BM1746_poll_rx(bm1746_solution_cb_t on_solution, void * ctx, uint16_t timeout_ms)
{
    ensure_parser_init();
    uint8_t rx_buf[256];
    int received = SERIAL_rx(rx_buf, (uint16_t)sizeof(rx_buf), timeout_ms);
    if (received <= 0) {
        return 0;
    }
    bm1746_stream_parser_feed(&s_parser, rx_buf, (size_t)received, on_runtime_short_resp, on_solution, ctx);
    return (size_t)received;
}

bool BM1746_request_tmp451_read(uint8_t tmp_reg)
{
#ifndef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    (void)tmp_reg;
    return false;
#else
    uint32_t req = bm1746_pack_i2c_misc_ctrl(BM1746_TMP451_I2C_ADDR, tmp_reg, false, 0u);
    if (!bm1746_tx_write_reg(false, 0x00u, BM1746_REG_I2C_CTRL, req)) {
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(20));
    return bm1746_tx_read_reg(false, 0x00u, BM1746_REG_I2C_CTRL);
#endif
}

float BM1746_get_cached_chip_temp(void)
{
    return s_tmp451_remote_c;
}

float BM1746_get_cached_board_temp(void)
{
    return s_tmp451_local_c;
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
