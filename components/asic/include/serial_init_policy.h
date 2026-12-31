#ifndef SERIAL_INIT_POLICY_H_
#define SERIAL_INIT_POLICY_H_

#include <stdbool.h>

typedef enum {
    SERIAL_UART_INSTALL = 0,
    SERIAL_UART_REUSE_RESET_BAUD = 1,
} serial_uart_init_action_t;

static inline serial_uart_init_action_t serial_uart_init_action(bool driver_installed)
{
    return driver_installed ? SERIAL_UART_REUSE_RESET_BAUD : SERIAL_UART_INSTALL;
}

/* ESP32-S3 UART hardware FIFO is 128 bytes. ESP-IDF defaults to an interrupt
 * at 120 bytes, leaving only 25.6 us at 3125000 baud (10 bits per byte).
 * Triggering at 32 bytes (matching stock) leaves 96 bytes = 307.2 us. */
#define SERIAL_HW_RX_FIFO_LEN          128
#define SERIAL_Z1_RX_FIFO_THRESHOLD    32

#endif /* SERIAL_INIT_POLICY_H_ */
