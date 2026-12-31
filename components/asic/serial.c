#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"

#include "driver/uart.h"

#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "soc/uart_struct.h"

#include "sdkconfig.h"
#include "serial.h"
#include "serial_init_policy.h"
#include "utils.h"

#define ECHO_TEST_TXD (17)
#define ECHO_TEST_RXD (18)
#define BUF_SIZE (1024)
/* One BM1746 solution is 1488 bytes. At 3125000 baud, 2048 bytes arrive in
 * about 6.6 ms, less than the time needed to verify one solution. */
#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
#define SERIAL_RX_BUF_SIZE (16384)
#else
#define SERIAL_RX_BUF_SIZE (BUF_SIZE * 2)
#endif

static const char *TAG = "serial";
static QueueHandle_t s_uart_events = NULL;
static SemaphoreHandle_t s_uart_events_mutex = NULL;
static serial_uart_stats_t s_uart_stats;
static portMUX_TYPE s_uart_stats_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile uint8_t s_rx_fifo_threshold = 0;
static volatile bool s_uart_isr_in_iram = false;

uint8_t SERIAL_get_rx_fifo_threshold(void)
{
    return s_rx_fifo_threshold;
}

bool SERIAL_is_uart_isr_in_iram(void)
{
    return s_uart_isr_in_iram;
}

void SERIAL_get_uart_stats(serial_uart_stats_t * out)
{
    uart_event_t event;
    if (s_uart_events_mutex != NULL &&
        xSemaphoreTake(s_uart_events_mutex, portMAX_DELAY) == pdTRUE) {
        for (unsigned i = 0; s_uart_events != NULL && i < 128u &&
             xQueueReceive(s_uart_events, &event, 0) == pdTRUE; i++) {
            portENTER_CRITICAL(&s_uart_stats_mux);
            switch (event.type) {
            case UART_FIFO_OVF:    s_uart_stats.fifo_overflows++; break;
            case UART_BUFFER_FULL: s_uart_stats.buffer_full++; break;
            case UART_FRAME_ERR:   s_uart_stats.frame_errors++; break;
            case UART_PARITY_ERR:  s_uart_stats.parity_errors++; break;
            case UART_BREAK:       s_uart_stats.breaks++; break;
            default: break;
            }
            portEXIT_CRITICAL(&s_uart_stats_mux);
        }
        xSemaphoreGive(s_uart_events_mutex);
    }
    if (out != NULL) {
        portENTER_CRITICAL(&s_uart_stats_mux);
        *out = s_uart_stats;
        portEXIT_CRITICAL(&s_uart_stats_mux);
    }
}

size_t SERIAL_rx_available(void)
{
    size_t available = 0;
    if (uart_is_driver_installed(UART_NUM_1)) {
        (void)uart_get_buffered_data_len(UART_NUM_1, &available);
    }
    return available;
}

esp_err_t SERIAL_init(void)
{
    ESP_LOGI(TAG, "Initializing serial");
    // Configure UART1 parameters
    uart_config_t uart_config = {
        .baud_rate = UART_FREQ,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 122,
    };
    // Configure UART1 parameters
    ESP_ERROR_CHECK_WITHOUT_ABORT(uart_param_config(UART_NUM_1, &uart_config));
    // Set UART1 pins(TX: IO17, RX: I018)
    ESP_ERROR_CHECK_WITHOUT_ABORT(uart_set_pin(UART_NUM_1, ECHO_TEST_TXD, ECHO_TEST_RXD, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    // Recovery re-runs ASIC init while the UART driver is still installed.
    // Reinstalling fails with "UART driver already installed", so reuse it and
    // return the port to the 115200 detection baud.
    if (serial_uart_init_action(uart_is_driver_installed(UART_NUM_1)) == SERIAL_UART_REUSE_RESET_BAUD) {
        ESP_LOGI(TAG, "UART driver already installed, reusing it at %d baud", UART_FREQ);
        ESP_ERROR_CHECK_WITHOUT_ABORT(uart_wait_tx_done(UART_NUM_1, 1000 / portTICK_PERIOD_MS));
        ESP_ERROR_CHECK_WITHOUT_ABORT(uart_set_baudrate(UART_NUM_1, UART_FREQ));
        uart_flush(UART_NUM_1);
#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
        esp_err_t threshold_err = uart_set_rx_full_threshold(UART_NUM_1, SERIAL_Z1_RX_FIFO_THRESHOLD);
        if (threshold_err == ESP_OK) {
            s_rx_fifo_threshold = SERIAL_Z1_RX_FIFO_THRESHOLD;
        }
        return threshold_err;
#else
        return ESP_OK;
#endif
    }

    // Mining build records UART driver errors through an event queue.
#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    QueueHandle_t events = NULL;
    if (s_uart_events_mutex == NULL) {
        s_uart_events_mutex = xSemaphoreCreateMutex();
        if (s_uart_events_mutex == NULL) {
            return ESP_ERR_NO_MEM;
        }
    }
    int intr_flags = 0;
#ifdef CONFIG_UART_ISR_IN_IRAM
    intr_flags = ESP_INTR_FLAG_IRAM;
#endif
    esp_err_t err = uart_driver_install(UART_NUM_1, SERIAL_RX_BUF_SIZE, BUF_SIZE * 2, 128, &events, intr_flags);
    if (err == ESP_OK) {
        s_uart_isr_in_iram = (intr_flags & ESP_INTR_FLAG_IRAM) != 0;
        portENTER_CRITICAL(&s_uart_stats_mux);
        s_uart_events = events;
        portEXIT_CRITICAL(&s_uart_stats_mux);
        err = uart_set_rx_full_threshold(UART_NUM_1, SERIAL_Z1_RX_FIFO_THRESHOLD);
        if (err == ESP_OK) {
            s_rx_fifo_threshold = SERIAL_Z1_RX_FIFO_THRESHOLD;
            ESP_LOGI(TAG, "UART1 RX FIFO interrupt threshold: %d of %d bytes",
                     SERIAL_Z1_RX_FIFO_THRESHOLD, SERIAL_HW_RX_FIFO_LEN);
        } else {
            ESP_LOGE(TAG, "Failed to set UART1 RX FIFO threshold: %d", (int)err);
        }
    }
    return err;
#else
    return uart_driver_install(UART_NUM_1, SERIAL_RX_BUF_SIZE, BUF_SIZE * 2, 0, NULL, 0);
#endif
}

bool SERIAL_is_initialized(void)
{
    return uart_is_driver_installed(UART_NUM_1);
}

esp_err_t SERIAL_set_baud(int baud)
{
    ESP_LOGI(TAG, "Changing UART baud to %i", baud);

    // Make sure that we are done writing before setting a new baudrate.
    ESP_ERROR_CHECK_WITHOUT_ABORT(uart_wait_tx_done(UART_NUM_1, 1000 / portTICK_PERIOD_MS));

    ESP_ERROR_CHECK_WITHOUT_ABORT(uart_set_baudrate(UART_NUM_1, baud));

#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
    if (uart_is_driver_installed(UART_NUM_1)) {
        esp_err_t err = uart_set_rx_full_threshold(UART_NUM_1, SERIAL_Z1_RX_FIFO_THRESHOLD);
        s_rx_fifo_threshold = err == ESP_OK ? SERIAL_Z1_RX_FIFO_THRESHOLD : 0;
        return err;
    }
#endif
    return ESP_OK;
}

int SERIAL_send(uint8_t *data, int len, bool debug)
{
    if (debug)
    {
        printf("tx: ");
        prettyHex((unsigned char *)data, len);
        printf("\n");
    }

    return uart_write_bytes(UART_NUM_1, (const char *)data, len);
}

/// @brief waits for a serial response from the device
/// @param buf buffer to read data into
/// @param buf number of ms to wait before timing out
/// @return number of bytes read, or -1 on error
int16_t SERIAL_rx(uint8_t *buf, uint16_t size, uint16_t timeout_ms)
{
    int16_t bytes_read = uart_read_bytes(UART_NUM_1, buf, size, timeout_ms / portTICK_PERIOD_MS);
    if (bytes_read < 0) {
        portENTER_CRITICAL(&s_uart_stats_mux);
        s_uart_stats.read_errors++;
        portEXIT_CRITICAL(&s_uart_stats_mux);
    }

    #if BM1397_SERIALRX_DEBUG || BM1366_SERIALRX_DEBUG || BM1368_SERIALRX_DEBUG || BM1370_SERIALRX_DEBUG || BM1373_SERIALRX_DEBUG
    size_t buff_len = 0;
    if (bytes_read > 0) {
        uart_get_buffered_data_len(UART_NUM_1, &buff_len);
        printf("rx: ");
        prettyHex((unsigned char*) buf, bytes_read);
        printf(" [%d]\n", buff_len);
    }
    #endif

    return bytes_read;
}

void SERIAL_debug_rx(void)
{
    int ret;
    uint8_t buf[100];

    ret = SERIAL_rx(buf, 100, 20);
    if (ret < 0)
    {
        fprintf(stderr, "unable to read data\n");
        return;
    }

    memset(buf, 0, 100);
}

void SERIAL_clear_buffer(void)
{
    uart_flush(UART_NUM_1);
}
