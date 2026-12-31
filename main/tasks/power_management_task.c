#include <string.h>
#include <math.h>
#include <stdio.h>
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "global_state.h"
#include "nvs_config.h"
#include "vcore.h"
#include "z1_power_seq.h"
#include "z1_temp_policy.h"
#include "z1_ramp.h"
#include "ISL68127.h"
#include "esp_system.h"
#include "bm1746_protocol.h"
#include "bm1746.h"
#include "esp_timer.h"
#include "thermal.h"
#include "power.h"
#include "asic.h"
#include "asic_common.h"
#include "zcash_hashrate.h"
#include "utils.h"
#include "asic_init.h"
#include "asic_reset.h"
#include "create_jobs_task.h"
#include "driver/uart.h"

#define POLL_RATE 100
#define MAX_TEMP 90.0
#define THROTTLE_TEMP 75.0
#define SAFE_TEMP 45.0
// A failed temperature read returns -1, which no overheat check can catch. While
// the ASIC is running, a sensor that keeps failing this long stops mining.
#define SENSOR_LOSS_MS 3000

#define VOLTAGE_START_THROTTLE 4900
#define VOLTAGE_MIN_THROTTLE 3500
#define VOLTAGE_RANGE (VOLTAGE_START_THROTTLE - VOLTAGE_MIN_THROTTLE)

#define TPS546_THROTTLE_TEMP 105.0
#define TPS546_MAX_TEMP 145.0

#define ASIC_REDUCTION 100.0

static const char * TAG = "power_management";

static z1_ramp_t z1_ramp;
static uint32_t z1_ramp_generation;
static bool z1_ramp_initialized;
static uint8_t z1_rail_errors;
static uint16_t z1_prev_status;
static uint16_t z1_prev_target_mv;
static bool z1_refresh_pending;

static void mining_stop(GlobalState * GLOBAL_STATE)
{
    ESP_LOGI(TAG, "Stopping mining");
    if (GLOBAL_STATE->DEVICE_CONFIG.family.id == Z1MINI) {
        BM1746_set_work_enabled(false);
        z1_ramp_initialized = false;
    }

    // Wind frequency down to 50 MHz before cutting power. This also updates
    // the transition tracker so the ramp starts from 50 MHz on next start,
    // rather than the stale pre-reset frequency.
    GLOBAL_STATE->POWER_MANAGEMENT_MODULE.frequency_value = 50;
    GLOBAL_STATE->POWER_MANAGEMENT_MODULE.expected_hashrate = 0;

    if (GLOBAL_STATE->DEVICE_CONFIG.family.id != Z1MINI) {
        ASIC_set_frequency(GLOBAL_STATE);
    }

    // Cut ASIC power and hold in reset
    VCORE_set_voltage(GLOBAL_STATE, 0.0f);
    asic_hold_reset_low();

    // Mark uninitialized immediately so tasks stop issuing UART commands
    GLOBAL_STATE->ASIC_initalized = false;

    // Give tasks time to complete any in-progress UART operation
    vTaskDelay(500 / portTICK_PERIOD_MS);

    // Flush any stale data from the UART buffers
    uart_flush(UART_NUM_1);
    vTaskDelay(100 / portTICK_PERIOD_MS);

    ESP_LOGI(TAG, "Mining stopped");
}

static uint8_t mining_start(GlobalState * GLOBAL_STATE)
{
    ESP_LOGI(TAG, "Starting mining");

    POWER_MANAGEMENT_init_frequency(GLOBAL_STATE);

    if (GLOBAL_STATE->DEVICE_CONFIG.family.id != Z1MINI) {
        // Restore voltage from NVS
        uint16_t voltage = nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE);
        VCORE_set_voltage(GLOBAL_STATE, (double) voltage / 1000.0);

        // Wait for voltage to stabilize before touching the ASIC
        vTaskDelay(500 / portTICK_PERIOD_MS);
    }

    // Clear any accumulated UART garbage before init
    uart_flush(UART_NUM_1);
    vTaskDelay(100 / portTICK_PERIOD_MS);

    // Stabilization delay of 2000ms prevents race conditions where tasks are
    // just starting to use the ASIC while power management tries to change frequency
    uint8_t chip_count = asic_initialize(GLOBAL_STATE, ASIC_INIT_RECOVERY, 2000);

    if (chip_count > 0) {
        ESP_LOGI(TAG, "Mining started successfully (%d chip(s))", chip_count);
    } else {
        ESP_LOGE(TAG, "Mining start failed - ASIC not detected");
    }

    return chip_count;
}

static float expected_hashrate(GlobalState * GLOBAL_STATE)
{
    if (GLOBAL_STATE->DEVICE_CONFIG.family.id == Z1MINI) {
        return (float)zcash_expected_hashrate(GLOBAL_STATE->POWER_MANAGEMENT_MODULE.frequency_value);
    }
    return GLOBAL_STATE->POWER_MANAGEMENT_MODULE.frequency_value * GLOBAL_STATE->DEVICE_CONFIG.family.asic.small_core_count * GLOBAL_STATE->DEVICE_CONFIG.family.asic_count / 1000.0;
}

float POWER_MANAGEMENT_get_nominal_hashrate(const GlobalState * GLOBAL_STATE)
{
    if (GLOBAL_STATE->POWER_MANAGEMENT_MODULE.expected_hashrate > 0.0f) {
        return GLOBAL_STATE->POWER_MANAGEMENT_MODULE.expected_hashrate;
    }

    float freq = nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY);
    if (freq <= 0.0f) {
        freq = (float)GLOBAL_STATE->DEVICE_CONFIG.family.asic.default_frequency_mhz;
    }

    if (GLOBAL_STATE->DEVICE_CONFIG.family.id == Z1MINI) {
        return (float)zcash_expected_hashrate(freq);
    }
    return (freq * (float)GLOBAL_STATE->DEVICE_CONFIG.family.asic.small_core_count * (float)GLOBAL_STATE->DEVICE_CONFIG.family.asic_count) / 1000.0f;
}

void POWER_MANAGEMENT_init_frequency(GlobalState * GLOBAL_STATE)
{
    float frequency = nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY);

    GLOBAL_STATE->POWER_MANAGEMENT_MODULE.frequency_value = frequency;
    GLOBAL_STATE->POWER_MANAGEMENT_MODULE.actual_frequency = 50.0;
    GLOBAL_STATE->POWER_MANAGEMENT_MODULE.expected_hashrate = expected_hashrate(GLOBAL_STATE);
    
    char expected_hashrate_str[16] = {0};
    if (GLOBAL_STATE->DEVICE_CONFIG.family.id == Z1MINI) {
        ESP_LOGI(TAG, "ASIC Frequency: %g MHz, Expected hashrate: %.3f kSol/s",
                 frequency, (double)GLOBAL_STATE->POWER_MANAGEMENT_MODULE.expected_hashrate / 1000.0);
    } else {
        suffixString(GLOBAL_STATE->POWER_MANAGEMENT_MODULE.expected_hashrate * 1e6, expected_hashrate_str, sizeof(expected_hashrate_str), 0);
        ESP_LOGI(TAG, "ASIC Frequency: %g MHz, Expected hashrate: %sH/s", frequency, expected_hashrate_str);
    }
}

void POWER_MANAGEMENT_task(void * pvParameters)
{
    ESP_LOGI(TAG, "Starting");

    GlobalState * GLOBAL_STATE = (GlobalState *) pvParameters;
    if (GLOBAL_STATE->DEVICE_CONFIG.family.id == Z1MINI) {
        esp_reset_reason_t reset = esp_reset_reason();
        ESP_LOGI(TAG, "ESP32 reset reason: %d%s", (int)reset,
                 reset == ESP_RST_BROWNOUT ? " (brownout)" : "");
    }
    uint32_t z1_last_status_ms = 0;
    int64_t z1_last_input_us = 0;
    bool z1_input_polled = false;

    PowerManagementModule * power_management = &GLOBAL_STATE->POWER_MANAGEMENT_MODULE;
    power_management->input_power = NAN;
    power_management->input_current = NAN;
    SystemModule * sys_module = &GLOBAL_STATE->SYSTEM_MODULE;

    POWER_MANAGEMENT_init_frequency(GLOBAL_STATE);
    
    float last_asic_frequency = power_management->frequency_value;

    vTaskDelay(500 / portTICK_PERIOD_MS);
    uint16_t last_core_voltage = 0.0;

    uint16_t last_known_asic_voltage = 0;
    float last_known_asic_frequency = 0.0;
    bool is_paused = false;
    int sensor_lost_ms = 0;
    z1_temp_policy_t z1_policy;
    bool z1_policy_running = false;
    bool z1_asic_was_initialized = false;
    bool z1_vr_fallback_logged = false;

    while (1) {
        if (GLOBAL_STATE->SELF_TEST_MODULE.is_finished) {
            ESP_LOGI(TAG, "Stopped");
            vTaskDelete(NULL);
            return;
        }

        power_management->voltage = Power_get_input_voltage(GLOBAL_STATE);
        Power_get_output(GLOBAL_STATE, &power_management->power, &power_management->current);
        power_management->core_voltage = VCORE_get_voltage_mv(GLOBAL_STATE);

        if (GLOBAL_STATE->DEVICE_CONFIG.family.id == Z1MINI) {
            int64_t input_now = esp_timer_get_time();
            if (!z1_input_polled || input_now - z1_last_input_us >= 1000000LL) {
                z1_input_polled = true;
                z1_last_input_us = input_now;
                float input_power = NAN, input_current = NAN;
                ISL68127_get_input_telemetry(&input_power, &input_current);
                /* Zero input power while the output is under load is not a valid reading. */
                if (input_power == 0.0f && power_management->power >= 20.0f) {
                    input_power = NAN;
                }
                power_management->input_power = input_power;
                power_management->input_current = input_current;
            }
        }

        if (GLOBAL_STATE->DEVICE_CONFIG.family.id == Z1MINI) {
            float remote_c = Thermal_get_chip_temp(GLOBAL_STATE);
            float local_c = GLOBAL_STATE->ASIC_initalized ? BM1746_get_cached_board_temp() : -1.0f;
            power_management->chip_temp_avg = z1_temp_select_asic(remote_c, true, local_c, true);
            power_management->chip_temp2_avg = -1.0f;
        } else {
            power_management->chip_temp_avg = Thermal_get_chip_temp(GLOBAL_STATE);
            power_management->chip_temp2_avg = Thermal_get_chip_temp2(GLOBAL_STATE);
        }

        power_management->vr_temp = Power_get_vreg_temp(GLOBAL_STATE);
        if (GLOBAL_STATE->DEVICE_CONFIG.family.id == Z1MINI) {
            /* Board 810 has no frequency ramp; report the PLL-locked frequency. */
            power_management->actual_frequency = GLOBAL_STATE->ASIC_initalized
                ? power_management->frequency_value
                : 0.0f;
        }
        // User pause, hardware fault, or all pools unreachable
        bool wants_stop = sys_module->mining_paused || sys_module->hardware_fault || sys_module->pools_unavailable;
        if (wants_stop && !is_paused) {
            mining_stop(GLOBAL_STATE);
            is_paused = true;
        } else if (!wants_stop && is_paused) {
            mining_start(GLOBAL_STATE);
            is_paused = false;
        }

        // If we've paused or have a hardware fault, skip doing anything else
        if (is_paused || sys_module->hardware_fault) {
            vTaskDelay(POLL_RATE / portTICK_PERIOD_MS);
            continue;
        }

        if (GLOBAL_STATE->DEVICE_CONFIG.family.id != Z1MINI &&
            GLOBAL_STATE->ASIC_initalized && !GLOBAL_STATE->SELF_TEST_MODULE.is_active && power_management->chip_temp_avg < 0) {
            sensor_lost_ms += POLL_RATE;
            if (sensor_lost_ms >= SENSOR_LOSS_MS) {
                ESP_LOGE(TAG, "ASIC temperature sensor not responding for %d ms, stopping", sensor_lost_ms);
                sys_module->hardware_fault = true;
                snprintf(sys_module->hardware_fault_msg, sizeof(sys_module->hardware_fault_msg), "ASIC temperature sensor not responding");
                sensor_lost_ms = 0;
                vTaskDelay(POLL_RATE / portTICK_PERIOD_MS);
                continue;
            }
        } else {
            sensor_lost_ms = 0;
        }

        bool z1_board = GLOBAL_STATE->DEVICE_CONFIG.family.id == Z1MINI;
        if (z1_board && GLOBAL_STATE->ASIC_initalized) {
            BM1746_poll_temperature_fallback();
        }
        z1_temp_action_t z1_action = Z1_TEMP_ACTION_NONE;
        if (z1_board) {
            uint32_t now_ms = (uint32_t)(esp_timer_get_time() / 1000);
            if (GLOBAL_STATE->ASIC_initalized && !z1_asic_was_initialized) {
                z1_temp_policy_reset(&z1_policy, now_ms);
                z1_policy_running = true;
                z1_vr_fallback_logged = false;
            }
            z1_asic_was_initialized = GLOBAL_STATE->ASIC_initalized;
            if (GLOBAL_STATE->ASIC_initalized && z1_policy_running && !GLOBAL_STATE->SELF_TEST_MODULE.is_active) {
                uint16_t cur_mv = nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE);
                float cur_mhz = nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY);
                z1_action = z1_temp_policy_update(&z1_policy, now_ms,
                                                  power_management->chip_temp_avg,
                                                  power_management->vr_temp,
                                                  cur_mv, cur_mhz);
            }
            if (z1_action == Z1_TEMP_ACTION_VR_FALLBACK) {
                if (!z1_vr_fallback_logged) {
                    ESP_LOGW(TAG, "ASIC temp unavailable, using VR temp (VR=%.1fC, limit=%.0fC)",
                             power_management->vr_temp, Z1_TEMP_VR_FALLBACK_OVERHEAT_C);
                    z1_vr_fallback_logged = true;
                }
                sys_module->asic_status = "ASIC temp N/A, using VR";
                snprintf(sys_module->hardware_fault_msg, sizeof(sys_module->hardware_fault_msg),
                         "ASIC temp unavailable, using VR temp");
            } else if (z1_action == Z1_TEMP_ACTION_NONE && z1_vr_fallback_logged &&
                       z1_temp_is_valid(power_management->chip_temp_avg)) {
                ESP_LOGI(TAG, "ASIC temperature recovered (%.1fC), leaving VR temp fallback",
                         power_management->chip_temp_avg);
                z1_vr_fallback_logged = false;
                if (sys_module->asic_status != NULL &&
                    strcmp(sys_module->asic_status, "ASIC temp N/A, using VR") == 0) {
                    sys_module->asic_status = NULL;
                }
                if (!sys_module->hardware_fault) {
                    sys_module->hardware_fault_msg[0] = '\0';
                }
            }
            if (z1_action == Z1_TEMP_ACTION_SENSOR_FAILSAFE) {
                ISL68127_log_faults("temperature sensor failure");
                ESP_LOGE(TAG, "ASIC temperature unknown for %u ms after startup grace (VR fallback ineligible), stopping",
                         (unsigned)Z1_TEMP_UNKNOWN_FAILSAFE_MS);
                sys_module->asic_status = "Temp sensor fault";
                sys_module->hardware_fault = true;
                snprintf(sys_module->hardware_fault_msg, sizeof(sys_module->hardware_fault_msg),
                         "ASIC temperature sensor not responding");
                mining_stop(GLOBAL_STATE);
                vTaskDelay(POLL_RATE / portTICK_PERIOD_MS);
                continue;
            }
        }

        bool asic_overheat =
            power_management->chip_temp_avg > THROTTLE_TEMP
            || (!z1_board && power_management->chip_temp2_avg > THROTTLE_TEMP);
        if (z1_board) {
            bool real_asic_hot = z1_temp_is_valid(power_management->chip_temp_avg) &&
                                 power_management->chip_temp_avg > Z1_TEMP_ASIC_OVERHEAT_C;
            float vr_limit = z1_vr_fallback_logged ? Z1_TEMP_VR_FALLBACK_OVERHEAT_C : Z1_TEMP_VR_OVERHEAT_C;
            bool real_vr_hot = z1_temp_is_valid(power_management->vr_temp) &&
                               power_management->vr_temp > vr_limit;
            asic_overheat = (z1_action == Z1_TEMP_ACTION_OVERHEAT) && (real_asic_hot || real_vr_hot);
        }

        if ((power_management->vr_temp > TPS546_THROTTLE_TEMP || asic_overheat) && (power_management->frequency_value > 50 || power_management->voltage > 1000)) {
            if (z1_board) {
                ISL68127_log_faults("overheat");
            }
            if (!z1_board && power_management->chip_temp2_avg > 0) {
                ESP_LOGE(TAG, "OVERHEAT! VR: %fC ASIC1: %fC ASIC2: %fC", power_management->vr_temp, power_management->chip_temp_avg, power_management->chip_temp2_avg);
            } else {
                ESP_LOGE(TAG, "OVERHEAT! VR: %fC ASIC: %fC", power_management->vr_temp, power_management->chip_temp_avg);
            }

            last_known_asic_voltage = nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE);
            last_known_asic_frequency = nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY);
            // Intentionally left in manual at 100% after recovery, so the user notices the device overheated.
            nvs_config_set_bool(NVS_CONFIG_AUTO_FAN_SPEED, false);
            nvs_config_set_u16(NVS_CONFIG_MANUAL_FAN_SPEED, 100);
            nvs_config_set_bool(NVS_CONFIG_OVERHEAT_MODE, true);
            ESP_LOGW(TAG, "Entering safe mode due to overheat condition. System operation halted.");
            mining_stop(GLOBAL_STATE);
            
            // Note: ASIC temperature readings are invalid when ASIC is powered down (returns -1)
            // For 600-series boards that use ASIC thermal diode, we rely on VR temp and fixed cooling time
            // For boards with EMC internal temp sensor, readings remain valid
            bool asic_temp_valid = GLOBAL_STATE->DEVICE_CONFIG.emc_internal_temp;
            if (z1_board) {
                sys_module->asic_status = NULL;
            }
            int cooling_cycles = 0;
            const int MIN_COOLING_CYCLES = 6; // Minimum 30 seconds cooling
            
            while (cooling_cycles < MIN_COOLING_CYCLES || power_management->vr_temp > TPS546_THROTTLE_TEMP - 10) {
                vTaskDelay(5000 / portTICK_PERIOD_MS); // Wait 5 seconds
                cooling_cycles++;
                
                power_management->vr_temp = Power_get_vreg_temp(GLOBAL_STATE);
                
                // Only check ASIC temps if they're valid (not using ASIC thermal diode)
                if (asic_temp_valid) {
                    power_management->chip_temp_avg = Thermal_get_chip_temp(GLOBAL_STATE);
                    power_management->chip_temp2_avg = Thermal_get_chip_temp2(GLOBAL_STATE);
                    ESP_LOGW(TAG, "Safe mode active (cycle %d) - VR: %.1f°C ASIC1: %.1f°C ASIC2: %.1f°C",
                             cooling_cycles, power_management->vr_temp, power_management->chip_temp_avg, power_management->chip_temp2_avg);
                    
                    // Continue if ASIC temps still too high
                    if (power_management->chip_temp_avg >  SAFE_TEMP || power_management->chip_temp2_avg > SAFE_TEMP) {
                        cooling_cycles = 0; // Reset cycle count if still hot
                    }
                } else {
                    // For boards using ASIC thermal diode (600 series), rely on VR temp and time
                    ESP_LOGW(TAG, "Safe mode active (cycle %d/%d) - VR: %.1f°C (ASIC temps unavailable while powered down)",
                             cooling_cycles, MIN_COOLING_CYCLES, power_management->vr_temp);
                }
            }
            if (z1_board) {
                /* Safety abort: stay stopped and keep the user's saved settings. */
                sys_module->asic_status = "Stopped after overheat";
                sys_module->hardware_fault = true;
                snprintf(sys_module->hardware_fault_msg, sizeof(sys_module->hardware_fault_msg),
                         "Overheat; mining stopped. Restart to resume");
                ESP_LOGE(TAG, "Z1 Mini remains stopped after overheat; saved voltage and frequency preserved");
                vTaskDelay(POLL_RATE / portTICK_PERIOD_MS);
                continue;
            }
            ESP_LOGI(TAG, "Temperature normalized after %d cooling cycles. Reinitializing ASIC...", cooling_cycles);
            
            uint16_t reduced_voltage = last_known_asic_voltage > ASIC_REDUCTION ? last_known_asic_voltage - ASIC_REDUCTION : 1000;
            float reduced_asic_frequency = last_known_asic_frequency > ASIC_REDUCTION ? last_known_asic_frequency - ASIC_REDUCTION : 400.0;

            // Never drop below the regulator's minimum core voltage. TPS546_set_vout()
            // rejects anything lower (out of range), which leaves the VR stuck in a
            // "power fault" — and the invalid value is persisted to NVS, so it survives
            // reboots. Frequency reduction still provides the cooling headroom.
            int16_t min_voltage = VCORE_get_voltage_min_mv(GLOBAL_STATE);
            if (min_voltage > 0 && reduced_voltage < min_voltage) {
                reduced_voltage = (uint16_t) min_voltage;
            }

            nvs_config_set_u16(NVS_CONFIG_ASIC_VOLTAGE, reduced_voltage);
            nvs_config_set_float(NVS_CONFIG_ASIC_FREQUENCY, reduced_asic_frequency);
            
            ESP_LOGI(TAG, "Restoring at reduced settings: %umV (was %umV), %.0f MHz (was %.0f MHz)",
                     reduced_voltage, last_known_asic_voltage, reduced_asic_frequency, last_known_asic_frequency);

            uint8_t chip_count = mining_start(GLOBAL_STATE);

            if (z1_board && chip_count == 0) {
                const char * why = GLOBAL_STATE->SYSTEM_MODULE.asic_status;
                ESP_LOGE(TAG, "Overheat recovery failed: %s", why != NULL ? why : "BM1746 init failed");
                /* Recovery did not start, so restore the settings saved before the overheat. */
                nvs_config_set_u16(NVS_CONFIG_ASIC_VOLTAGE, last_known_asic_voltage);
                nvs_config_set_float(NVS_CONFIG_ASIC_FREQUENCY, last_known_asic_frequency);
                GLOBAL_STATE->SYSTEM_MODULE.asic_status = "Overheat recovery failed";
            }

            if (chip_count > 0) {
                // Frequency reduction will now be applied by normal power management loop
                nvs_config_set_bool(NVS_CONFIG_OVERHEAT_MODE, false);
                ESP_LOGI(TAG, "Resuming normal operation. Reduced frequency (%.0f MHz) will be applied automatically.", reduced_asic_frequency);
            }
        }

        uint16_t core_voltage = GLOBAL_STATE->SELF_TEST_MODULE.is_active
                                 ? GLOBAL_STATE->DEVICE_CONFIG.family.asic.default_voltage_mv
                                 : nvs_config_get_u16(NVS_CONFIG_ASIC_VOLTAGE);
        float asic_frequency = GLOBAL_STATE->SELF_TEST_MODULE.is_active
                                 ? GLOBAL_STATE-> DEVICE_CONFIG.family.asic.default_frequency_mhz
                                 : nvs_config_get_float(NVS_CONFIG_ASIC_FREQUENCY);

        if (GLOBAL_STATE->DEVICE_CONFIG.family.id == Z1MINI) {
            if (GLOBAL_STATE->ASIC_initalized && !BM1746_uart_is_reserved()) {
                uint32_t ramp_now = (uint32_t)(esp_timer_get_time() / 1000);
                if (core_voltage < Z1_POWER_MIN_MV || core_voltage > Z1_POWER_MAX_MV ||
                    !(asic_frequency >= (float)BM1746_PLL_MIN_MHZ &&
                      asic_frequency <= (float)BM1746_PLL_MAX_MHZ)) {
                    ESP_LOGE(TAG, "Z1 Mini settings outside safety limits: %u mV / %.0f MHz; stopping",
                             (unsigned)core_voltage, (double)asic_frequency);
                    sys_module->asic_status = "Settings outside safety limits";
                    sys_module->hardware_fault = true;
                    snprintf(sys_module->hardware_fault_msg, sizeof(sys_module->hardware_fault_msg),
                             "Voltage or frequency outside safety limits");
                    mining_stop(GLOBAL_STATE);
                    vTaskDelay(POLL_RATE / portTICK_PERIOD_MS);
                    continue;
                }
                uint16_t target_mv = core_voltage;
                float requested_f = asic_frequency;
                uint16_t target_mhz = (uint16_t)(requested_f + 0.5f);
                float asic_c = BM1746_get_cached_chip_temp();
                uint32_t generation = BM1746_init_generation();

                if (!z1_ramp_initialized || generation != z1_ramp_generation) {
                    z1_ramp_reset(&z1_ramp, Z1_RAMP_START_MV, z1_ramp_start_freq(target_mhz), ramp_now);
                    z1_ramp_generation = generation;
                    z1_ramp_initialized = true;
                    z1_rail_errors = 0;
                    z1_prev_status = 0;
                    z1_prev_target_mv = target_mv;
                    z1_last_status_ms = ramp_now;
                    ESP_LOGI(TAG, "Z1 Mini holding at %u mV / %u MHz until ASIC temperature is valid; target %u mV / %u MHz",
                             (unsigned)z1_ramp.mv, (unsigned)z1_ramp.mhz, (unsigned)target_mv, (unsigned)target_mhz);
                }

                bool rail_anomaly = z1_ramp_regulator_anomaly(power_management->core_voltage,
                                                              power_management->vr_temp, z1_ramp.mv);
                /* Zero output power is expected only before work is sent. */
                if (BM1746_work_enabled() && power_management->power <= 0.0f) {
                    ISL68127_log_faults("zero output power while mining");
                }
                if (rail_anomaly) {
                    if (z1_rail_errors < 255) z1_rail_errors++;
                    ISL68127_log_faults("invalid regulator telemetry");
                    if (z1_rail_errors == 1) {
                        ESP_LOGW(TAG, "Z1 Mini regulator anomaly: core=%d mV (commanded %u), VR=%.1f C, power=%.1f W",
                                 (int)power_management->core_voltage, (unsigned)z1_ramp.mv,
                                 power_management->vr_temp, power_management->power);
                    }
                } else {
                    z1_rail_errors = 0;
                }

                if ((uint32_t)(ramp_now - z1_last_status_ms) >= 1000u) {
                    z1_last_status_ms = ramp_now;
                    uint16_t status = 0;
                    if (ISL68127_read_status_word(&status) != ESP_OK) {
                        ISL68127_log_faults("STATUS_WORD read failed");
                        z1_prev_status = 0xFFFF;
                    } else {
                        if (status != 0 && status != z1_prev_status) {
                            ISL68127_log_faults("STATUS_WORD reports a fault");
                        }
                        z1_prev_status = status;
                    }
                }

                if (!z1_ramp_temp_valid(asic_c) && !z1_ramp.unknown && z1_ramp.mv != Z1_RAMP_START_MV) {
                    ISL68127_log_faults("ASIC temperature unavailable");
                }

                const char * failure = NULL;
                if (z1_rail_errors >= 10) {
                    failure = "Core regulator fault";
                } else if (z1_ramp.unknown &&
                           (uint32_t)(ramp_now - z1_ramp.unknown_since_ms) >= Z1_RAMP_SENSOR_TIMEOUT_MS &&
                           !z1_ramp_temp_valid(asic_c)) {
                    failure = "ASIC temperature sensor fault";
                }

                if (failure == NULL) {
                    uint16_t value = 0;
                    bool was_enabled = z1_ramp.work_enabled;
                    z1_ramp_action_t action = z1_ramp_next(&z1_ramp, ramp_now, target_mv, target_mhz,
                                                          asic_c, power_management->vr_temp,
                                                          power_management->core_voltage,
                                                          !rail_anomaly, &value);
                    if (action == Z1_RAMP_SET_VOLTAGE) {
                        esp_err_t err = VCORE_set_voltage(GLOBAL_STATE, (double)value / 1000.0);
                        if (err != ESP_OK) {
                            failure = "Core voltage ramp failed";
                        } else {
                            z1_ramp_commit(&z1_ramp, action, value, (uint32_t)(esp_timer_get_time() / 1000));
                        }
                    } else if (action == Z1_RAMP_SET_FREQUENCY) {
                        float actual = BM1746_send_hash_frequency((float)value);
                        if (actual < 0.0f) {
                            ESP_LOGD(TAG, "Z1 Mini UART busy; deferring frequency step");
                        } else if (actual == 0.0f) {
                            failure = "ASIC frequency ramp failed";
                        } else {
                            z1_ramp_commit(&z1_ramp, action, value, (uint32_t)(esp_timer_get_time() / 1000));
                        }
                    }

                    if (asic_frequency != last_asic_frequency) {
                        power_management->frequency_value = (float)target_mhz;
                        power_management->expected_hashrate = expected_hashrate(GLOBAL_STATE);
                        last_asic_frequency = asic_frequency;
                        z1_refresh_pending = true;
                    }
                    if (target_mv != z1_prev_target_mv) {
                        z1_prev_target_mv = target_mv;
                        z1_refresh_pending = true;
                    }
                    if (z1_ramp.work_enabled && z1_refresh_pending && failure == NULL) {
                        z1_refresh_pending = false;
                        /* Preserve the existing generic difficulty selection for BM1746 initialization. */
                        uint8_t difficulty_power = calculate_effective_asic_difficulty(
                            power_management->frequency_value * GLOBAL_STATE->DEVICE_CONFIG.family.asic.small_core_count *
                            GLOBAL_STATE->DEVICE_CONFIG.family.asic_count / 1000.0);
                        ASIC_set_difficulty(GLOBAL_STATE, difficulty_power);
                        if (GLOBAL_STATE->create_jobs_task_handle != NULL) {
                            xTaskNotify(GLOBAL_STATE->create_jobs_task_handle, CREATE_JOBS_NOTIFY_REFRESH, eSetValueWithOverwrite);
                        }
                    }
                    if (z1_ramp.work_enabled && !was_enabled && failure == NULL) {
                        ESP_LOGI(TAG, "Z1 Mini ramp complete: %u mV / %u MHz, ASIC %.1f C; sending work",
                                 (unsigned)z1_ramp.mv, (unsigned)z1_ramp.mhz, asic_c);
                    }
                    BM1746_set_work_enabled(failure == NULL && z1_ramp.work_enabled);
                }

                power_management->actual_frequency = (float)z1_ramp.mhz;
                if (failure != NULL) {
                    BM1746_set_work_enabled(false);
                    ESP_LOGE(TAG, "%s; stopping Z1 Mini", failure);
                    ISL68127_log_faults(failure);
                    sys_module->asic_status = failure;
                    sys_module->hardware_fault = true;
                    snprintf(sys_module->hardware_fault_msg, sizeof(sys_module->hardware_fault_msg), "%s", failure);
                    mining_stop(GLOBAL_STATE);
                    vTaskDelay(POLL_RATE / portTICK_PERIOD_MS);
                    continue;
                }
            }
        } else if (core_voltage != last_core_voltage) {
            ESP_LOGI(TAG, "setting new vcore voltage to %umV", core_voltage);
            VCORE_set_voltage(GLOBAL_STATE, (double) core_voltage / 1000.0);
            last_core_voltage = core_voltage;
        }

        if (GLOBAL_STATE->DEVICE_CONFIG.family.id != Z1MINI && asic_frequency != last_asic_frequency) {
            ESP_LOGI(TAG, "New ASIC frequency requested: %g MHz (current: %g MHz)", asic_frequency, last_asic_frequency);

            power_management->frequency_value = asic_frequency;
            power_management->expected_hashrate = expected_hashrate(GLOBAL_STATE);

            ASIC_set_frequency(GLOBAL_STATE);
            uint8_t difficulty_power = calculate_effective_asic_difficulty(power_management->expected_hashrate);
            ASIC_set_difficulty(GLOBAL_STATE, difficulty_power);
            if (GLOBAL_STATE->create_jobs_task_handle != NULL) {
                xTaskNotify(GLOBAL_STATE->create_jobs_task_handle, CREATE_JOBS_NOTIFY_REFRESH, eSetValueWithOverwrite);
            }

            last_asic_frequency = asic_frequency;
        }

        // Check for changing of overheat mode
        bool new_overheat_mode = nvs_config_get_bool(NVS_CONFIG_OVERHEAT_MODE);
        
        if (new_overheat_mode != sys_module->overheat_mode) {
            sys_module->overheat_mode = new_overheat_mode;
            ESP_LOGI(TAG, "Overheat mode updated to: %d", sys_module->overheat_mode);
        }

        VCORE_check_fault(GLOBAL_STATE);

        // looper:
        vTaskDelay(POLL_RATE / portTICK_PERIOD_MS);
    }
}
