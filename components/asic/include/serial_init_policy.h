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

#endif /* SERIAL_INIT_POLICY_H_ */
