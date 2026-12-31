#!/usr/bin/env python3
"""Compile the actual ASIC serial driver against a simulated ESP-IDF UART."""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]

STUB = r'''
#ifndef STUB_H
#define STUB_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
#define ESP_ERR_NO_MEM 0x101
typedef void *QueueHandle_t;
typedef void *SemaphoreHandle_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)(x))
#define portEXIT_CRITICAL(x) ((void)(x))
#define portMAX_DELAY 0xffffffffu
#define portTICK_PERIOD_MS 1
#define pdTRUE 1
#define UART_NUM_1 1
#define UART_DATA_8_BITS 3
#define UART_PARITY_DISABLE 0
#define UART_STOP_BITS_1 1
#define UART_HW_FLOWCTRL_DISABLE 0
#define UART_PIN_NO_CHANGE -1
#define ESP_INTR_FLAG_IRAM (1 << 10)
#define ESP_LOGI(tag, ...) ((void)(tag))
#define ESP_LOGE(tag, ...) ((void)(tag))
#define ESP_ERROR_CHECK_WITHOUT_ABORT(x) ((void)(x))
enum { UART_FIFO_OVF, UART_BUFFER_FULL, UART_FRAME_ERR, UART_PARITY_ERR, UART_BREAK };
typedef struct { int type; } uart_event_t;
typedef struct {
 int baud_rate, data_bits, parity, stop_bits, flow_ctrl, rx_flow_ctrl_thresh;
} uart_config_t;
SemaphoreHandle_t xSemaphoreCreateMutex(void);
int xSemaphoreTake(SemaphoreHandle_t s, unsigned t);
int xSemaphoreGive(SemaphoreHandle_t s);
int xQueueReceive(QueueHandle_t q, void *item, unsigned t);
bool uart_is_driver_installed(int port);
esp_err_t uart_get_buffered_data_len(int port, size_t *n);
esp_err_t uart_param_config(int port, const uart_config_t *c);
esp_err_t uart_set_pin(int port, int tx, int rx, int rts, int cts);
esp_err_t uart_driver_install(int port, int rx, int tx, int q, QueueHandle_t *out, int flags);
esp_err_t uart_wait_tx_done(int port, unsigned t);
esp_err_t uart_set_baudrate(int port, int baud);
esp_err_t uart_flush(int port);
esp_err_t uart_set_rx_full_threshold(int port, int threshold);
int uart_write_bytes(int port, const void *data, size_t len);
int uart_read_bytes(int port, void *data, uint32_t len, unsigned t);
void prettyHex(unsigned char *buf, int len);
#endif
'''

TEST = r'''
#include <assert.h>
#include <stdio.h>
#include "../components/asic/serial.c"

static bool installed;
static int threshold = 120, baud, installs, threshold_calls;
static int install_error, threshold_error;

SemaphoreHandle_t xSemaphoreCreateMutex(void) { static int x; return &x; }
int xSemaphoreTake(SemaphoreHandle_t s, unsigned t) { (void)s; (void)t; return pdTRUE; }
int xSemaphoreGive(SemaphoreHandle_t s) { (void)s; return pdTRUE; }
int xQueueReceive(QueueHandle_t q, void *item, unsigned t) { (void)q; (void)item; (void)t; return 0; }
bool uart_is_driver_installed(int port) { assert(port == UART_NUM_1); return installed; }
esp_err_t uart_get_buffered_data_len(int port, size_t *n) { (void)port; *n = 0; return ESP_OK; }
esp_err_t uart_param_config(int port, const uart_config_t *c) {
 assert(port == UART_NUM_1); assert(c->flow_ctrl == UART_HW_FLOWCTRL_DISABLE);
 baud = c->baud_rate; return ESP_OK;
}
esp_err_t uart_set_pin(int port, int tx, int rx, int rts, int cts) {
 (void)port; (void)rts; (void)cts; assert(tx == 17 && rx == 18); return ESP_OK;
}
static int last_intr_flags = 0;
esp_err_t uart_driver_install(int port, int rx, int tx, int q, QueueHandle_t *out, int flags) {
 static int queue;
 last_intr_flags = flags;
 (void)queue;
 assert(port == UART_NUM_1 && !installed && tx == 2048);
 if (install_error) return install_error;
 installed = true; installs++; threshold = 120;
#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
 assert(rx == 16384 && q == 128 && out != NULL); *out = &queue;
#else
 (void)q; (void)out; assert(rx == 2048);
#endif
 return ESP_OK;
}
esp_err_t uart_wait_tx_done(int port, unsigned t) { (void)port; (void)t; return ESP_OK; }
esp_err_t uart_set_baudrate(int port, int b) { assert(port == UART_NUM_1); baud = b; return ESP_OK; }
esp_err_t uart_flush(int port) { (void)port; return ESP_OK; }
esp_err_t uart_set_rx_full_threshold(int port, int value) {
 assert(port == UART_NUM_1 && installed && value > 0 && value < 128);
 threshold_calls++;
 if (threshold_error) return threshold_error;
 threshold = value; return ESP_OK;
}
int uart_write_bytes(int port, const void *data, size_t len) { (void)port; (void)data; return (int)len; }
int uart_read_bytes(int port, void *data, uint32_t len, unsigned t) {
 (void)port; (void)data; (void)len; (void)t; return 0;
}
void prettyHex(unsigned char *buf, int len) { (void)buf; (void)len; }

/* Simulate a 1488-byte burst with a fixed interrupt service latency. */
static bool survives_latency(int full_threshold, int latency_us)
{
 int fifo = 0, countdown = -1;
 for (int i = 0; i < 1488; i++) {
  fifo++;
  if (fifo > 128) return false;
  if (countdown < 0 && fifo >= full_threshold)
   countdown = (latency_us * 10 + 31) / 32; /* 3.2 us per byte */
  if (countdown >= 0) {
   if (countdown == 0) { fifo = 0; countdown = -1; }
   else countdown--;
  }
 }
 return true;
}

int main(void)
{
 assert(SERIAL_get_rx_fifo_threshold() == 0);
 install_error = ESP_FAIL;
 assert(SERIAL_init() == ESP_FAIL);
 assert(threshold_calls == 0);
 install_error = 0;

 assert(SERIAL_init() == ESP_OK);
 assert(installs == 1 && baud == 115200);
 assert(SERIAL_set_baud(3125000) == ESP_OK);
 assert(baud == 3125000);

#ifdef CONFIG_HONEY_BADGER_Z1_ENABLE_MINING
#ifdef CONFIG_UART_ISR_IN_IRAM
 assert((last_intr_flags & ESP_INTR_FLAG_IRAM) != 0);
 assert(SERIAL_is_uart_isr_in_iram());
#else
 assert(last_intr_flags == 0);
 assert(!SERIAL_is_uart_isr_in_iram());
#endif
 assert(threshold == 32 && SERIAL_get_rx_fifo_threshold() == 32);
 assert(!survives_latency(120, 100));
 assert(survives_latency(threshold, 100));
 assert(survives_latency(threshold, 200));
 assert(survives_latency(threshold, 300));

 threshold = 120; /* recovery/reinitialization must restore the threshold */
 assert(SERIAL_init() == ESP_OK);
 assert(installs == 1 && baud == 115200 && threshold == 32);

 threshold_error = ESP_FAIL;
 assert(SERIAL_init() == ESP_FAIL);
 assert(SERIAL_set_baud(3125000) == ESP_FAIL);
 assert(SERIAL_get_rx_fifo_threshold() == 0);
 threshold_error = 0;
 assert(SERIAL_set_baud(3125000) == ESP_OK);
 assert(SERIAL_get_rx_fifo_threshold() == 32);

 installed = false;
 threshold_error = ESP_FAIL;
 assert(SERIAL_init() == ESP_FAIL);
#else
 assert(!survives_latency(threshold, 100));
 assert(threshold_calls == 0 && threshold == 120);
 assert(SERIAL_init() == ESP_OK);
 assert(installs == 1 && threshold == 120);
#endif
 puts("Z1 serial UART threshold checks passed");
 return 0;
}
'''

def main():
    config = (ROOT / "sdkconfig.z1-mining").read_text().splitlines()
    assert "CONFIG_UART_ISR_IN_IRAM=y" in config
    with tempfile.TemporaryDirectory() as tmp:
        tmp = Path(tmp)
        headers = [
            "freertos/FreeRTOS.h", "freertos/task.h", "freertos/queue.h",
            "freertos/semphr.h", "driver/uart.h", "esp_log.h",
            "soc/uart_struct.h", "sdkconfig.h", "utils.h", "esp_err.h", "esp_intr_alloc.h",
        ]
        (tmp / "stub.h").write_text(STUB)
        for name in headers:
            p = tmp / name
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text('#include "stub.h"\n')
        source = tmp / "test.c"
        source.write_text(TEST.replace(
            '#include "../components/asic/serial.c"',
            '#include "' + str(ROOT / "components/asic/serial.c") + '"'))
        for enabled in (False, True):
            binary = tmp / ("test-on" if enabled else "test-off")
            cmd = ["gcc", "-std=c11", "-Wall", "-Wextra", "-Werror",
                   "-I", str(tmp), "-I", str(ROOT / "components/asic/include")]
            if enabled:
                cmd.extend(["-DCONFIG_HONEY_BADGER_Z1_ENABLE_MINING=1", "-DCONFIG_UART_ISR_IN_IRAM=1"])
            subprocess.run(cmd + ["-o", str(binary), str(source)], check=True)
            subprocess.run([str(binary)], check=True)

if __name__ == "__main__":
    main()
