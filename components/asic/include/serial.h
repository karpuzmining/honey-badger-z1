#ifndef SERIAL_H_
#define SERIAL_H_

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t fifo_overflows;
    uint32_t buffer_full;
    uint32_t frame_errors;
    uint32_t parity_errors;
    uint32_t breaks;
    uint32_t read_errors;
} serial_uart_stats_t;

void SERIAL_get_uart_stats(serial_uart_stats_t * out);
size_t SERIAL_rx_available(void);
uint8_t SERIAL_get_rx_fifo_threshold(void);
bool SERIAL_is_uart_isr_in_iram(void);

typedef enum
{
    JOB_PACKET = 0,
    CMD_PACKET = 1,
} packet_type_t;

#define UART_FREQ 115200

int SERIAL_send(uint8_t *, int, bool);
esp_err_t SERIAL_init(void);
void SERIAL_debug_rx(void);
int16_t SERIAL_rx(uint8_t *, uint16_t, uint16_t);
void SERIAL_clear_buffer(void);
esp_err_t SERIAL_set_baud(int baud);
bool SERIAL_is_initialized(void);

#endif /* SERIAL_H_ */
