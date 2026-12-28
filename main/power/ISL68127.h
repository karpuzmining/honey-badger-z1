#ifndef ISL68127_H_
#define ISL68127_H_

#include "esp_err.h"

/*
 * ISL68127 is the observed Z1 Mini core regulator.
 * I2C address, enable GPIO, and PMBus rail mapping are unknown until the
 * flash dump or a schematic. This stub does not talk to hardware.
 */

esp_err_t ISL68127_init(void);
esp_err_t ISL68127_set_voltage(float core_voltage);
int16_t ISL68127_get_voltage_mv(void);

#endif /* ISL68127_H_ */
