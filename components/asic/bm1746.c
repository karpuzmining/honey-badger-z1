#include "bm1746.h"

#include "esp_log.h"
#include "global_state.h"

static const char * TAG = "bm1746";

uint8_t BM1746_init(GlobalState * GLOBAL_STATE)
{
    (void)GLOBAL_STATE;
    ESP_LOGE(TAG, "BM1746 driver is not implemented. UART pins, reset polarity, and the chip protocol still need the Z1 Mini flash dump.");
    return 0;
}

void BM1746_send_work(GlobalState * GLOBAL_STATE, const asic_job_t * next_job)
{
    (void)GLOBAL_STATE;
    (void)next_job;
    ESP_LOGW(TAG, "BM1746_send_work ignored: protocol is not implemented");
}

void BM1746_set_version_mask(uint32_t version_mask)
{
    (void)version_mask;
}

int BM1746_set_max_baud(void)
{
    ESP_LOGW(TAG, "BM1746 baud rate is unknown until the flash dump");
    return 0;
}

float BM1746_send_hash_frequency(float frequency)
{
    ESP_LOGW(TAG, "BM1746 frequency set is not implemented (requested %.2f MHz)", frequency);
    return frequency;
}

task_result * BM1746_process_work(GlobalState * GLOBAL_STATE)
{
    (void)GLOBAL_STATE;
    return NULL;
}

void BM1746_read_registers(GlobalState * GLOBAL_STATE)
{
    (void)GLOBAL_STATE;
}

void BM1746_set_difficulty(uint8_t difficulty_power)
{
    (void)difficulty_power;
}
