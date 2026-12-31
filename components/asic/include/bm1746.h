#ifndef BM1746_H_
#define BM1746_H_

#include <stdbool.h>
#include <stdint.h>
#include "asic.h"
#include "asic_job.h"
#include "bm1746_protocol.h"
#include "serial.h"

typedef struct GlobalState GlobalState;

/*
 * Vimu Z1 Mini BM1746 driver (UART1 TX GPIO 17 / RX GPIO 18).
 *
 * Host-to-chip frames start with 0x55 0xAA, chip-to-host with 0xAA 0x55.
 * Starts at 115200 baud (reg 0x1C = 0x07003A01) and switches to 3,125,000 baud
 * (reg 0x1C = 0x07002001) once chip ID 0x1746 is confirmed.
 *
 * Full init, fast baud switch, PLL programming, and work dispatch remain
 * guarded behind CONFIG_HONEY_BADGER_Z1_ENABLE_MINING (default n).
 */

#define BM1746_OBSERVED_DEFAULT_FREQUENCY_MHZ 800
#define BM1746_OBSERVED_DEFAULT_VOLTAGE_MV    780
#define BM1746_OBSERVED_ABS_MAX_FREQUENCY_MHZ 925
#define BM1746_OBSERVED_ABS_MIN_VOLTAGE_MV    700
#define BM1746_OBSERVED_ABS_MAX_VOLTAGE_MV    1200

uint8_t BM1746_init(GlobalState * GLOBAL_STATE);
void BM1746_send_work(GlobalState * GLOBAL_STATE, const asic_job_t * next_job);
bool BM1746_send_zcash_header(uint8_t job_id, const uint8_t header140[BM1746_WORK_HEADER_LEN]);
#define BM1746_RX_CORE 1
bool BM1746_rx_start(void);
void BM1746_rx_bind(bm1746_solution_cb_t on_solution, void * ctx);
void BM1746_get_uart_stats(serial_uart_stats_t * out);
size_t BM1746_poll_rx(bm1746_solution_cb_t on_solution, void * ctx, uint16_t timeout_ms);
bool BM1746_request_tmp451_read(uint8_t tmp_reg);
void BM1746_set_temperature_poller_active(bool active);
void BM1746_poll_temperature_fallback(void);
float BM1746_get_cached_chip_temp(void);
float BM1746_get_cached_board_temp(void);
void BM1746_tmp451_reset_cache(void);
void BM1746_get_parser_stats(bm1746_parser_stats_t * out, uint32_t * dropped_no_cb);
const char * BM1746_last_init_failure(void);
void BM1746_uart_reserve(void);
void BM1746_uart_release(void);
bool BM1746_uart_is_reserved(void);
void BM1746_set_version_mask(uint32_t version_mask);
int BM1746_set_max_baud(void);
float BM1746_send_hash_frequency(float frequency);
void BM1746_set_work_enabled(bool enabled);
bool BM1746_work_enabled(void);
uint32_t BM1746_init_generation(void);
task_result * BM1746_process_work(GlobalState * GLOBAL_STATE);
void BM1746_read_registers(GlobalState * GLOBAL_STATE);
void BM1746_set_difficulty(uint8_t difficulty_power);

#endif /* BM1746_H_ */
