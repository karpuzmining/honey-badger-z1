#ifndef ISL68127_H_
#define ISL68127_H_

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

/*
 * ISL68127 core regulator driver for the Vimu Z1 Mini (board 810).
 * I2C address 0x50, PAGE 0, IC_DEVICE_ID 0xAD = 0x49D22800,
 * CLEAR_FAULTS 0x03, VOUT_COMMAND 0x21 (mV), READ_VOUT 0x8B (mV).
 */
#define ISL68127_MIN_MV 700
#define ISL68127_MAX_MV 1200

esp_err_t ISL68127_init(void);
bool ISL68127_is_ready(void);
esp_err_t ISL68127_clear_faults(void);
esp_err_t ISL68127_set_voltage(float core_voltage);
int16_t ISL68127_get_voltage_mv(void);
float ISL68127_get_temperature_c(void);
bool ISL68127_get_vin_v(float * vin_v);
bool ISL68127_get_iout_a(float * iout_a);
bool ISL68127_get_pout_w(float * pout_w);
/* Optional input telemetry. Unavailable values are returned as NAN. */
void ISL68127_get_input_telemetry(float * pin_w, float * iin_ma);

esp_err_t ISL68127_read_status_word(uint16_t * status);
void ISL68127_log_faults(const char * reason);

#endif /* ISL68127_H_ */
