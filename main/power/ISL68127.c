#include "ISL68127.h"

#include "esp_log.h"

static const char * TAG = "ISL68127";

esp_err_t ISL68127_init(void)
{
    ESP_LOGW(TAG, "ISL68127 init skipped: I2C address and enable pin are unknown pending the Z1 Mini flash dump");
    return ESP_ERR_NOT_SUPPORTED;
}

esp_err_t ISL68127_set_voltage(float core_voltage)
{
    ESP_LOGW(TAG, "ISL68127 set voltage skipped (requested %.3f V): regulator bring-up is blocked on the flash dump", core_voltage);
    return ESP_ERR_NOT_SUPPORTED;
}

int16_t ISL68127_get_voltage_mv(void)
{
    return 0;
}
