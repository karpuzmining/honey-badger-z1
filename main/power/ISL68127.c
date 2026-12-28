#include "ISL68127.h"

#include "esp_check.h"
#include "esp_log.h"
#include "i2c_bitaxe.h"

static const char * TAG = "ISL68127";

/* Recovered from the stock Z1 Mini image. */
#define ISL68127_I2C_ADDR 0x50
#define ISL68127_PAGE 0x00
#define ISL68127_VOUT_COMMAND 0x21
#define ISL68127_READ_VOUT 0x8B /* PMBus READ_VOUT (0x8D is READ_TEMPERATURE_1) */
#define ISL68127_IC_DEVICE_ID 0xAD
#define ISL68127_DEVICE_ID 0x49D22800u
#define ISL68127_MIN_MV 700
#define ISL68127_MAX_MV 1200

static i2c_master_dev_handle_t isl_dev_handle;
static bool isl_ready = false;

static esp_err_t isl_select_page(void)
{
    return i2c_bitaxe_register_write_byte(isl_dev_handle, ISL68127_PAGE, 0);
}

esp_err_t ISL68127_init(void)
{
    isl_ready = false;
    ESP_RETURN_ON_ERROR(i2c_bitaxe_add_device(ISL68127_I2C_ADDR, &isl_dev_handle, TAG), TAG, "Failed to add ISL68127");

    uint8_t id_bytes[4] = {0};
    ESP_RETURN_ON_ERROR(i2c_bitaxe_register_read(isl_dev_handle, ISL68127_IC_DEVICE_ID, id_bytes, sizeof(id_bytes)),
                        TAG, "Failed to read IC_DEVICE_ID");

    uint32_t device_id = ((uint32_t)id_bytes[0]) |
                         ((uint32_t)id_bytes[1] << 8) |
                         ((uint32_t)id_bytes[2] << 16) |
                         ((uint32_t)id_bytes[3] << 24);
    if (device_id != ISL68127_DEVICE_ID) {
        ESP_LOGE(TAG, "ISL68127 not found, IC_DEVICE_ID=0x%08lX", (unsigned long)device_id);
        return ESP_ERR_NOT_FOUND;
    }

    ESP_RETURN_ON_ERROR(isl_select_page(), TAG, "Failed to select PAGE 0");
    isl_ready = true;
    ESP_LOGI(TAG, "ISL68127 ready at I2C 0x%02X PAGE 0", ISL68127_I2C_ADDR);
    return ESP_OK;
}

esp_err_t ISL68127_set_voltage(float core_voltage)
{
    if (!isl_ready) {
        ESP_LOGW(TAG, "ISL68127 set voltage skipped: regulator is not initialized");
        return ESP_ERR_INVALID_STATE;
    }

    /* Keep the core rail down until BM1746 job framing is implemented. */
    if (core_voltage != 0.0f) {
        ESP_LOGW(TAG, "ISL68127 voltage write held at 0 V (requested %.3f V): BM1746 mining is not enabled", core_voltage);
        core_voltage = 0.0f;
    }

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

int16_t ISL68127_get_voltage_mv(void)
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

    return (int16_t)(raw[0] | (raw[1] << 8));
}
