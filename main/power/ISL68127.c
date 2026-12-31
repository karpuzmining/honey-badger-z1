#include "ISL68127.h"
#include "ISL68127_decode.h"

#include "esp_check.h"
#include "esp_log.h"
#include "i2c_bitaxe.h"
#include "sdkconfig.h"
#include "esp_timer.h"
#include <stdio.h>
#include <math.h>

static const char * TAG = "ISL68127";

/* Recovered from the stock Z1 Mini image. */
#define ISL68127_I2C_ADDR 0x50
#define ISL68127_PAGE 0x00
#define ISL68127_CLEAR_FAULTS 0x03
#define ISL68127_VOUT_COMMAND 0x21
#define ISL68127_READ_VOUT 0x8B /* PMBus READ_VOUT (0x8D is READ_TEMPERATURE_1) */
#define ISL68127_READ_TEMPERATURE_1 0x8D
/* Stock readers: READ_VIN 0x88 (0x42017859), READ_IOUT 0x8C (0x42017b8e),
 * READ_POUT 0x96 (0x42017b32). Each reads a word and sign-extends it to
 * 16 bits (0x42144118); VIN is divided by 1000, IOUT by 10, POUT is used as is. */
#define ISL68127_READ_VIN 0x88
#define ISL68127_READ_IOUT 0x8C
#define ISL68127_READ_POUT 0x96
#define ISL68127_READ_PIN 0x97
#define ISL68127_READ_IIN 0x89
#define ISL68127_INPUT_RETRY_US 60000000LL
#define ISL68127_IC_DEVICE_ID 0xAD

static i2c_master_dev_handle_t isl_dev_handle = NULL;
static bool isl_ready = false;
static int64_t isl_input_retry_at[2];
static bool isl_input_failed[2];

static esp_err_t isl_select_page(void)
{
    return i2c_bitaxe_register_write_byte(isl_dev_handle, ISL68127_PAGE, 0);
}

bool ISL68127_is_ready(void)
{
    return isl_ready;
}

static esp_err_t ISL68127_clear_faults_locked(void)
{
    if (isl_dev_handle == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    ESP_RETURN_ON_ERROR(isl_select_page(), TAG, "Failed to select PAGE 0");
    return i2c_bitaxe_register_write_addr(isl_dev_handle, ISL68127_CLEAR_FAULTS);
}

static esp_err_t ISL68127_init_locked(void)
{
    isl_ready = false;
    isl_input_failed[0] = false;
    isl_input_failed[1] = false;
    if (isl_dev_handle == NULL) {
        ESP_RETURN_ON_ERROR(i2c_bitaxe_add_device(ISL68127_I2C_ADDR, &isl_dev_handle, TAG), TAG, "Failed to add ISL68127");
    }

    uint8_t id_bytes[ISL68127_ID_BLOCK_LEN] = {0};
    ESP_RETURN_ON_ERROR(i2c_bitaxe_register_read(isl_dev_handle, ISL68127_IC_DEVICE_ID, id_bytes, sizeof(id_bytes)),
                        TAG, "Failed to read IC_DEVICE_ID");

    uint32_t device_id = 0;
    if (!isl68127_decode_id_block(id_bytes, sizeof(id_bytes), &device_id)) {
        ESP_LOGE(TAG, "ISL68127 not found, invalid IC_DEVICE_ID block count=0x%02X", (unsigned)id_bytes[0]);
        return ESP_ERR_NOT_FOUND;
    }
    if (device_id != ISL68127_DEVICE_ID) {
        ESP_LOGE(TAG, "ISL68127 not found, IC_DEVICE_ID=0x%08lX", (unsigned long)device_id);
        return ESP_ERR_NOT_FOUND;
    }

    ESP_RETURN_ON_ERROR(isl_select_page(), TAG, "Failed to select PAGE 0");
    esp_err_t clear_err = i2c_bitaxe_register_write_addr(isl_dev_handle, ISL68127_CLEAR_FAULTS);
    if (clear_err != ESP_OK) {
        ESP_LOGW(TAG, "ISL68127 CLEAR_FAULTS (0x03) returned %s", esp_err_to_name(clear_err));
    }

    isl_ready = true;
    ESP_LOGI(TAG, "ISL68127 ID OK (IC_DEVICE_ID=0x%08lX) at I2C 0x%02X PAGE 0", (unsigned long)device_id, ISL68127_I2C_ADDR);
    return ESP_OK;
}

static esp_err_t ISL68127_set_voltage_locked(float core_voltage)
{
    if (!isl_ready) {
        ESP_LOGW(TAG, "ISL68127 set voltage skipped: regulator is not initialized");
        return ESP_ERR_INVALID_STATE;
    }

#ifndef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    /* Keep the core rail down when Z1 Mini mining is disabled. */
    if (core_voltage != 0.0f) {
        ESP_LOGW(TAG, "ISL68127 voltage write held at 0 V (requested %.3f V): CONFIG_HONEY_BADGER_Z1_ENABLE_MINING is off", core_voltage);
        core_voltage = 0.0f;
    }
#else
    /* Stock ISL68127::setVoltage(0.0f) returns without writing VOUT_COMMAND; GPIO 10 disables the buck. */
    if (core_voltage == 0.0f) {
        return ESP_OK;
    }
#endif

    int mv = (int)(core_voltage * 1000.0f + 0.5f);
    if (core_voltage == 0.0f) {
        mv = 0;
    } else if (mv < ISL68127_MIN_MV || mv > ISL68127_MAX_MV) {
        ESP_LOGE(TAG, "Target voltage %.3f V out of allowed range [0.70, 1.20] V", core_voltage);
        return ESP_ERR_INVALID_ARG;
    }

    ESP_RETURN_ON_ERROR(isl_select_page(), TAG, "Failed to select PAGE 0");
    /* Stock firmware writes VOUT_COMMAND as millivolts. */
    ESP_RETURN_ON_ERROR(i2c_bitaxe_register_write_word(isl_dev_handle, ISL68127_VOUT_COMMAND, (uint16_t)mv),
                        TAG, "Failed to write VOUT_COMMAND");
    ESP_LOGI(TAG, "VOUT set to %.3f V (PAGE 0)", mv / 1000.0f);
    return ESP_OK;
}

static int16_t ISL68127_get_voltage_mv_locked(void)
{
    if (!isl_ready) {
        return 0;
    }

    if (isl_select_page() != ESP_OK) {
        return 0;
    }

    uint8_t raw[2] = {0};
    if (i2c_bitaxe_register_read(isl_dev_handle, ISL68127_READ_VOUT, raw, sizeof(raw)) != ESP_OK) {
        return 0;
    }

    return isl68127_decode_vout(raw);
}

static float ISL68127_get_temperature_c_locked(void)
{
    if (!isl_ready) {
        return -1.0f;
    }
    if (isl_select_page() != ESP_OK) {
        return -1.0f;
    }

    uint8_t raw[2] = {0};
    if (i2c_bitaxe_register_read(isl_dev_handle, ISL68127_READ_TEMPERATURE_1, raw, sizeof(raw)) != ESP_OK) {
        return -1.0f;
    }

    /* Stock ISL68127 temperature read (0x42017a75) converts the 0x8D word as a signed 16-bit integer. */
    return (float)isl68127_decode_vout(raw);
}

static bool isl_read_signed_word(uint8_t reg, int16_t * out)
{
    if (!isl_ready || out == NULL) {
        return false;
    }
    if (isl_select_page() != ESP_OK) {
        return false;
    }
    uint8_t raw[2] = {0};
    if (i2c_bitaxe_register_read(isl_dev_handle, reg, raw, sizeof(raw)) != ESP_OK) {
        return false;
    }
    *out = isl68127_decode_vout(raw);
    return true;
}

static bool ISL68127_get_vin_v_locked(float * vin_v)
{
    int16_t raw = 0;
    if (vin_v == NULL || !isl_read_signed_word(ISL68127_READ_VIN, &raw)) {
        return false;
    }
    uint8_t b[2] = {(uint8_t)(raw & 0xFF), (uint8_t)((raw >> 8) & 0xFF)};
    *vin_v = isl68127_decode_vin_v(b);
    return true;
}

static bool ISL68127_get_iout_a_locked(float * iout_a)
{
    int16_t raw = 0;
    if (iout_a == NULL || !isl_read_signed_word(ISL68127_READ_IOUT, &raw)) {
        return false;
    }
    uint8_t b[2] = {(uint8_t)(raw & 0xFF), (uint8_t)((raw >> 8) & 0xFF)};
    *iout_a = isl68127_decode_iout_a(b);
    return true;
}

static bool ISL68127_get_pout_w_locked(float * pout_w)
{
    int16_t raw = 0;
    if (pout_w == NULL || !isl_read_signed_word(ISL68127_READ_POUT, &raw)) {
        return false;
    }
    uint8_t b[2] = {(uint8_t)(raw & 0xFF), (uint8_t)((raw >> 8) & 0xFF)};
    *pout_w = isl68127_decode_pout_w(b);
    return true;
}

void ISL68127_get_input_telemetry(float * pin_w, float * iin_ma)
{
    if (pin_w) *pin_w = NAN;
    if (iin_ma) *iin_ma = NAN;
    if (i2c_bitaxe_transaction_begin() != ESP_OK) return;

    if (isl_ready) {
        int64_t now = esp_timer_get_time();
        const uint8_t regs[2] = {ISL68127_READ_PIN, ISL68127_READ_IIN};
        float * outputs[2] = {pin_w, iin_ma};
        bool page_selected = false;
        bool page_failed = false;
        for (int i = 0; i < 2; i++) {
            if (!outputs[i]) continue;
            if (isl_input_failed[i] && now < isl_input_retry_at[i]) continue;

            uint8_t raw[2] = {0};
            esp_err_t err = ESP_FAIL;
            if (!page_selected && !page_failed) {
                err = i2c_bitaxe_register_write_byte_optional(isl_dev_handle, ISL68127_PAGE, 0);
                page_selected = err == ESP_OK;
                page_failed = !page_selected;
            }
            if (page_selected) {
                err = i2c_bitaxe_register_read_optional(isl_dev_handle, regs[i], raw, sizeof(raw));
            }
            if (err != ESP_OK) {
                /* Unsupported or failing optional commands must not stall the
                 * power task or flood the log. Retry each field once a minute. */
                isl_input_failed[i] = true;
                isl_input_retry_at[i] = esp_timer_get_time() + ISL68127_INPUT_RETRY_US;
                continue;
            }
            isl_input_failed[i] = false;
            if (i == 0) {
                isl68127_decode_pin_w(raw, outputs[i]);
            } else {
                isl68127_decode_iin_ma(raw, outputs[i]);
            }
        }
    }
    i2c_bitaxe_transaction_end();
}

/* Every public regulator operation owns the I2C bus for its complete transaction. */
esp_err_t ISL68127_init(void)
{
    esp_err_t lock_err = i2c_bitaxe_transaction_begin();
    if (lock_err != ESP_OK) {
        return lock_err;
    }
    esp_err_t result = ISL68127_init_locked();
    i2c_bitaxe_transaction_end();
    return result;
}

esp_err_t ISL68127_clear_faults(void)
{
    esp_err_t lock_err = i2c_bitaxe_transaction_begin();
    if (lock_err != ESP_OK) {
        return lock_err;
    }
    esp_err_t result = ISL68127_clear_faults_locked();
    i2c_bitaxe_transaction_end();
    return result;
}

esp_err_t ISL68127_set_voltage(float core_voltage)
{
    esp_err_t lock_err = i2c_bitaxe_transaction_begin();
    if (lock_err != ESP_OK) {
        return lock_err;
    }
    esp_err_t result = ISL68127_set_voltage_locked(core_voltage);
    i2c_bitaxe_transaction_end();
    return result;
}

int16_t ISL68127_get_voltage_mv(void)
{
    esp_err_t lock_err = i2c_bitaxe_transaction_begin();
    if (lock_err != ESP_OK) {
        return 0;
    }
    int16_t result = ISL68127_get_voltage_mv_locked();
    i2c_bitaxe_transaction_end();
    return result;
}

float ISL68127_get_temperature_c(void)
{
    esp_err_t lock_err = i2c_bitaxe_transaction_begin();
    if (lock_err != ESP_OK) {
        return -1.0f;
    }
    float result = ISL68127_get_temperature_c_locked();
    i2c_bitaxe_transaction_end();
    return result;
}

bool ISL68127_get_vin_v(float *vin_v)
{
    esp_err_t lock_err = i2c_bitaxe_transaction_begin();
    if (lock_err != ESP_OK) {
        return false;
    }
    bool result = ISL68127_get_vin_v_locked(vin_v);
    i2c_bitaxe_transaction_end();
    return result;
}

bool ISL68127_get_iout_a(float *iout_a)
{
    esp_err_t lock_err = i2c_bitaxe_transaction_begin();
    if (lock_err != ESP_OK) {
        return false;
    }
    bool result = ISL68127_get_iout_a_locked(iout_a);
    i2c_bitaxe_transaction_end();
    return result;
}

bool ISL68127_get_pout_w(float *pout_w)
{
    esp_err_t lock_err = i2c_bitaxe_transaction_begin();
    if (lock_err != ESP_OK) {
        return false;
    }
    bool result = ISL68127_get_pout_w_locked(pout_w);
    i2c_bitaxe_transaction_end();
    return result;
}


static void isl_log_byte(const char * name, uint8_t reg)
{
    uint8_t v = 0;
    esp_err_t err = i2c_bitaxe_register_read(isl_dev_handle, reg, &v, 1);
    if (err == ESP_OK) {
        ESP_LOGW(TAG, "%s (0x%02X) = 0x%02X", name, (unsigned)reg, (unsigned)v);
    } else {
        ESP_LOGW(TAG, "%s (0x%02X) read failed: %s", name, (unsigned)reg, esp_err_to_name(err));
    }
}

esp_err_t ISL68127_read_status_word(uint16_t * status)
{
    if (status == NULL || !isl_ready) {
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = i2c_bitaxe_transaction_begin();
    if (err != ESP_OK) {
        return err;
    }
    uint8_t raw[2] = {0};
    err = isl_select_page();
    if (err == ESP_OK) {
        err = i2c_bitaxe_register_read(isl_dev_handle, 0x79, raw, sizeof(raw));
    }
    if (err == ESP_OK) {
        *status = (uint16_t)(raw[0] | (raw[1] << 8));
    }
    i2c_bitaxe_transaction_end();
    return err;
}

void ISL68127_log_faults(const char * reason)
{
    static int64_t last_us = 0;
    static bool logged = false;
    esp_err_t err = i2c_bitaxe_transaction_begin();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "Cannot read regulator faults (%s): %s", reason, esp_err_to_name(err));
        return;
    }
    int64_t now = esp_timer_get_time();
    if (logged && now - last_us < 5000000) {
        i2c_bitaxe_transaction_end();
        return;
    }
    logged = true;
    last_us = now;

    ESP_LOGW(TAG, "Reading ISL68127 fault status: %s", reason);
    if (isl_dev_handle != NULL) {
        err = isl_select_page();
        uint8_t raw[2] = {0};
        if (err == ESP_OK) {
            err = i2c_bitaxe_register_read(isl_dev_handle, 0x79, raw, sizeof(raw));
        }
        if (err == ESP_OK) {
            ESP_LOGW(TAG, "STATUS_WORD (0x79) = 0x%04X", (unsigned)(raw[0] | (raw[1] << 8)));
        } else {
            ESP_LOGE(TAG, "STATUS_WORD (0x79) read failed: %s", esp_err_to_name(err));
        }
        /* Keep trying each requested register even if STATUS_WORD itself failed,
         * but stop quickly when the whole controller or bus is unreachable. */
        if (err == ESP_OK || isl_select_page() == ESP_OK) {
            uint8_t probe = 0;
            if (err == ESP_OK || i2c_bitaxe_register_read(isl_dev_handle, 0x78, &probe, 1) == ESP_OK) {
                isl_log_byte("STATUS_VOUT", 0x7A);
                isl_log_byte("STATUS_IOUT", 0x7B);
                isl_log_byte("STATUS_INPUT", 0x7C);
                isl_log_byte("STATUS_TEMPERATURE", 0x7D);
                isl_log_byte("STATUS_CML", 0x7E);
                isl_log_byte("STATUS_OTHER", 0x7F);
                isl_log_byte("STATUS_MFR_SPECIFIC", 0x80);
            } else {
                ESP_LOGE(TAG, "STATUS fault registers unavailable: regulator does not respond");
            }
        } else {
            ESP_LOGE(TAG, "STATUS fault registers unavailable: PAGE 0 selection failed");
        }
    }
    i2c_bitaxe_transaction_end();
}
