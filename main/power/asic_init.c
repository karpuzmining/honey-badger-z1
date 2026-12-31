#include "asic_init.h"
#include "global_state.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "asic.h"
#include "asic_common.h"
#include "serial.h"
#include "asic_reset.h"
#include "device_config.h"
#include "bm1746.h"
#include "ISL68127.h"
#include "vcore.h"
#include "z1_power_seq.h"
#include "z1_ramp.h"
#include "thermal.h"
#include "nvs_config.h"
#include "sdkconfig.h"

static const char *TAG = "asic_init";

#define INIT_RESET_LOW_MS 100
#define INIT_RESET_RELEASE_MS 100

#define RETRY_RESET_LOW_MS 10
#define RETRY_RESET_RELEASE_MS 100

#define ASIC_UART_SETTLE_MS 20

#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
static bool z1_set_buck_cb(bool enable, void * ctx)
{
    (void)ctx;
    return VCORE_z1_set_buck_enable(enable) == ESP_OK;
}

static bool z1_set_reset_cb(bool release_high, void * ctx)
{
    (void)ctx;
    return (release_high ? asic_release_reset_high() : asic_hold_reset_low()) == ESP_OK;
}

static bool z1_prep_reg_cb(void * ctx)
{
    (void)ctx;
    if (!ISL68127_is_ready()) {
        return ISL68127_init() == ESP_OK;
    }
    return ISL68127_clear_faults() == ESP_OK;
}

static bool z1_write_vout_cb(uint16_t mv, void * ctx)
{
    (void)ctx;
    return ISL68127_set_voltage((float)mv / 1000.0f) == ESP_OK;
}

static int16_t z1_read_vout_cb(void * ctx)
{
    (void)ctx;
    return ISL68127_get_voltage_mv();
}

static void z1_delay_cb(uint32_t ms, void * ctx)
{
    (void)ctx;
    vTaskDelay(pdMS_TO_TICKS(ms));
}
#endif

uint8_t asic_initialize(GlobalState *GLOBAL_STATE, asic_init_mode_t mode, uint32_t stabilization_delay_ms)
{
    const char *mode_str = (mode == ASIC_INIT_COLD_BOOT) ? "cold boot" : "recovery";
    const uint8_t max_attempts = GLOBAL_STATE->DEVICE_CONFIG.family.asic.init_retry_attempts > 0
                                     ? GLOBAL_STATE->DEVICE_CONFIG.family.asic.init_retry_attempts
                                     : 1;
    ESP_LOGI(TAG, "Starting ASIC initialization (%s mode)", mode_str);

    if (GLOBAL_STATE->DEVICE_CONFIG.family.asic.id == BM1746) {
        BM1746_set_work_enabled(false);
        GLOBAL_STATE->ASIC_initalized = false;
        BM1746_uart_reserve();
#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
        ESP_LOGI(TAG, "Starting Z1 Mini power-up sequence and BM1746 Equihash ASIC init");

        const z1_power_ops_t ops = {
            .set_buck_enable = z1_set_buck_cb,
            .set_asic_reset = z1_set_reset_cb,
            .prepare_regulator = z1_prep_reg_cb,
            .write_vout_mv = z1_write_vout_cb,
            .read_vout_mv = z1_read_vout_cb,
            .delay_ms = z1_delay_cb,
        };

        if (Thermal_set_fan_percent(&GLOBAL_STATE->DEVICE_CONFIG, 1.0f) != ESP_OK) {
            ESP_LOGW(TAG, "Could not start Z1 Mini fan before core power-up");
        } else {
            GLOBAL_STATE->POWER_MANAGEMENT_MODULE.fan_perc = 100.0f;
        }
        uint16_t applied_mv = 0;
        int16_t last_vout_mv = 0;
        z1_power_seq_result_t seq = z1_power_up_sequence(&ops, GLOBAL_STATE, Z1_RAMP_START_MV, &applied_mv, &last_vout_mv);
        if (seq != Z1_POWER_SEQ_OK) {
            ESP_LOGE(TAG, "Z1 Mini core supply not confirmed (result=%d, READ_VOUT=%d mV, target=%u mV); aborting BM1746 init",
                     (int)seq, (int)last_vout_mv, (unsigned)applied_mv);
            ISL68127_log_faults("core power-up failed");
            GLOBAL_STATE->ASIC_initalized = false;
            GLOBAL_STATE->SYSTEM_MODULE.asic_status = "Z1 core supply failed";
            BM1746_uart_release();
            return 0;
        }

        GLOBAL_STATE->POWER_MANAGEMENT_MODULE.frequency_value =
            nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY);

        uint8_t chips = BM1746_init(GLOBAL_STATE);
        if (chips == 0) {
            ESP_LOGE(TAG, "BM1746 init failed after core power-up; cutting buck and holding reset low");
            ISL68127_log_faults("BM1746 initialization failed");
            (void)VCORE_z1_set_buck_enable(false);
            (void)asic_hold_reset_low();
            GLOBAL_STATE->ASIC_initalized = false;
            const char * why = BM1746_last_init_failure();
            GLOBAL_STATE->SYSTEM_MODULE.asic_status = (why != NULL) ? why : "BM1746 init failed";
            BM1746_uart_release();
            return 0;
        }

        GLOBAL_STATE->ASIC_initalized = true;
        /* NULL keeps the normal screens; a non-NULL asic_status takes over the display. */
        GLOBAL_STATE->SYSTEM_MODULE.asic_status = NULL;
        ESP_LOGI(TAG, "Z1 Mini VOUT readback confirmed: %d mV (target %u mV)", (int)last_vout_mv, (unsigned)applied_mv);
        ESP_LOGI(TAG, "Z1 Mini ASIC reset released");
        if (stabilization_delay_ms > 0) {
            vTaskDelay(pdMS_TO_TICKS(stabilization_delay_ms));
        }
        BM1746_uart_release();
        return chips;
#else
        ESP_LOGW(TAG, "BM1746 mining stays off: probing chip ID only, buck off and ASIC reset asserted");
        (void)VCORE_z1_set_buck_enable(false);
        (void)asic_hold_reset_low();
        uint8_t chips = BM1746_init(GLOBAL_STATE);
        GLOBAL_STATE->SYSTEM_MODULE.asic_status = "BM1746 mining disabled";
        BM1746_uart_release();
        return chips;
#endif
    }

    if (asic_reset(INIT_RESET_LOW_MS, INIT_RESET_RELEASE_MS) != ESP_OK) {
        GLOBAL_STATE->SYSTEM_MODULE.asic_status = "ASIC reset failed";
        ESP_LOGE(TAG, "ASIC reset failed!");
        return 0;
    }

    // Check actual UART state for safety
    bool uart_initialized = SERIAL_is_initialized();
    
    // Verify mode matches actual state
    if (mode == ASIC_INIT_COLD_BOOT && uart_initialized) {
        ESP_LOGW(TAG, "Cold boot mode but UART already initialized - will reset baud only");
    } else if (mode == ASIC_INIT_RECOVERY && !uart_initialized) {
        ESP_LOGW(TAG, "Recovery mode but UART not initialized - will do full init");
    }
    
    // Use actual state for decision, not just mode
    if (!uart_initialized) {
        // Fresh boot - full UART initialization
        ESP_LOGI(TAG, "Performing full UART initialization");
        SERIAL_init();
    } else {
        // Live recovery - ASIC was reset, UART needs baud reset to 115200
        // This preserves the running system and avoids reboot
        ESP_LOGI(TAG, "UART already initialized, resetting baud to %d", UART_FREQ);
        SERIAL_set_baud(UART_FREQ);
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    uint8_t chip_count = 0;
    for (uint8_t attempt = 1; attempt <= max_attempts; attempt++) {
        if (attempt > 1) {
            ESP_LOGW(TAG, "Resetting and re-probing %s chain (%u/%u)",
                     GLOBAL_STATE->DEVICE_CONFIG.family.asic.name, attempt, max_attempts);
            if (SERIAL_set_baud(UART_FREQ) != ESP_OK ||
                asic_reset(RETRY_RESET_LOW_MS, RETRY_RESET_RELEASE_MS) != ESP_OK) {
                GLOBAL_STATE->SYSTEM_MODULE.asic_status = "ASIC retry reset failed";
                ESP_LOGE(TAG, "%s retry reset failed", GLOBAL_STATE->DEVICE_CONFIG.family.asic.name);
                return 0;
            }
        }

        SERIAL_clear_buffer();
        vTaskDelay(pdMS_TO_TICKS(ASIC_UART_SETTLE_MS));

        ESP_LOGI(TAG, "Detecting ASIC chips... attempt %u/%u", attempt, max_attempts);
        clear_asic_chain_error();
        chip_count = ASIC_init(GLOBAL_STATE);

        if (chip_count > 0) {
            break;
        }
    }
    
    if (chip_count == 0) {
        const char *chain_error = get_asic_chain_error();
        ESP_LOGE(TAG, "ASIC initialization failed - chip chain detection failed");
        GLOBAL_STATE->SYSTEM_MODULE.asic_status = chain_error != NULL ? chain_error : "ASIC chain detection failed";
        return 0;
    }

    int max_baud = ASIC_set_max_baud(GLOBAL_STATE);
    if (max_baud == 0 || SERIAL_set_baud(max_baud) != ESP_OK) {
        GLOBAL_STATE->SYSTEM_MODULE.asic_status = "ASIC UART configuration failed";
        ESP_LOGE(TAG, "Failed to configure ASIC UART");
        return 0;
    }
    SERIAL_clear_buffer();

    GLOBAL_STATE->ASIC_initalized = true;
    double difficulty_hashrate = GLOBAL_STATE->POWER_MANAGEMENT_MODULE.expected_hashrate;
    if (GLOBAL_STATE->DEVICE_CONFIG.family.id == Z1MINI) {
        /* Expected BM1746 output is telemetry only; keep the previous initialization behavior. */
        difficulty_hashrate = GLOBAL_STATE->POWER_MANAGEMENT_MODULE.frequency_value *
                              GLOBAL_STATE->DEVICE_CONFIG.family.asic.small_core_count *
                              GLOBAL_STATE->DEVICE_CONFIG.family.asic_count / 1000.0;
    }
    uint8_t difficulty_power = calculate_effective_asic_difficulty(difficulty_hashrate);
    ASIC_set_difficulty(GLOBAL_STATE, difficulty_power);
    
    if (stabilization_delay_ms > 0) {
        ESP_LOGI(TAG, "Waiting %u ms for tasks to stabilize...", stabilization_delay_ms);
        vTaskDelay(pdMS_TO_TICKS(stabilization_delay_ms));
    }

    ESP_LOGI(TAG, "ASIC initialized successfully with %d chip(s) (%s mode)", chip_count, mode_str);
    return chip_count;
}
