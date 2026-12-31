#ifndef W5500_PROBE_H_
#define W5500_PROBE_H_

#include "device_pins.h"
#include "esp_err.h"

/* SPI probe only. Full Ethernet netif bring-up is still separate. */
esp_err_t w5500_probe(const EthPins * pins);

#endif /* W5500_PROBE_H_ */
