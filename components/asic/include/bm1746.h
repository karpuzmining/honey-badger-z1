#ifndef BM1746_H_
#define BM1746_H_

#include <stdint.h>
#include "asic.h"
#include "asic_job.h"

typedef struct GlobalState GlobalState;

/*
 * BM1746 bring-up is blocked on the Z1 Mini flash dump.
 * Observed stock settings from /api/system/asic are recorded here.
 * UART framing, chip ID, and pin map are intentionally absent.
 */

#define BM1746_OBSERVED_DEFAULT_FREQUENCY_MHZ 800
#define BM1746_OBSERVED_DEFAULT_VOLTAGE_MV    780
#define BM1746_OBSERVED_ABS_MAX_FREQUENCY_MHZ 925
#define BM1746_OBSERVED_ABS_MIN_VOLTAGE_MV    700
#define BM1746_OBSERVED_ABS_MAX_VOLTAGE_MV    1200

uint8_t BM1746_init(GlobalState * GLOBAL_STATE);
void BM1746_send_work(GlobalState * GLOBAL_STATE, const asic_job_t * next_job);
void BM1746_set_version_mask(uint32_t version_mask);
int BM1746_set_max_baud(void);
float BM1746_send_hash_frequency(float frequency);
task_result * BM1746_process_work(GlobalState * GLOBAL_STATE);
void BM1746_read_registers(GlobalState * GLOBAL_STATE);
void BM1746_set_difficulty(uint8_t difficulty_power);

#endif /* BM1746_H_ */
