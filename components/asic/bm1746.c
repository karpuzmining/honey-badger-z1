#include "bm1746.h"

#include "crc.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "global_state.h"
#include "serial.h"

static const char * TAG = "bm1746";

/* Stock UART is UART1, TX GPIO 17, RX GPIO 18, 115200 before the baud switch. */
#define BM1746_CHIP_ID_CMD 0x52
#define BM1746_CHIP_ID_LEN 0x05

static void bm1746_build_read(uint8_t * frame, uint8_t chip_addr, uint8_t reg)
{
    frame[0] = 0x55;
    frame[1] = 0xAA;
    frame[2] = BM1746_CHIP_ID_CMD;
    frame[3] = BM1746_CHIP_ID_LEN;
    frame[4] = chip_addr;
    frame[5] = reg;
    frame[6] = crc5(frame + 2, 4);
}

uint8_t BM1746_init(GlobalState * GLOBAL_STATE)
{
    (void)GLOBAL_STATE;

    if (SERIAL_init() != ESP_OK) {
        ESP_LOGE(TAG, "BM1746 UART init failed");
        return 0;
    }

    uint8_t frame[7];
    bm1746_build_read(frame, 0x00, 0x00);
    SERIAL_clear_buffer();
    if (SERIAL_send(frame, sizeof(frame), true) < 0) {
        ESP_LOGE(TAG, "BM1746 chip-ID probe transmit failed");
        return 0;
    }

    uint8_t response[16] = {0};
    int received = SERIAL_rx(response, sizeof(response), 300);
    if (received <= 0) {
        ESP_LOGW(TAG, "No BM1746 chip-ID response at 115200. ASIC reset stays asserted and mining stays off.");
        return 0;
    }

    ESP_LOGI(TAG, "BM1746 UART replied with %d bytes; job and solution framing are still incomplete, so mining stays off", received);
    return 0;
}

void BM1746_send_work(GlobalState * GLOBAL_STATE, const asic_job_t * next_job)
{
    (void)GLOBAL_STATE;
    (void)next_job;
    ESP_LOGW(TAG, "BM1746_send_work ignored: Equihash job frames are not implemented");
}

void BM1746_set_version_mask(uint32_t version_mask)
{
    (void)version_mask;
}

int BM1746_set_max_baud(void)
{
    ESP_LOGW(TAG, "BM1746 stays at 115200 until the fast-baud switch is verified");
    return 0;
}

float BM1746_send_hash_frequency(float frequency)
{
    ESP_LOGW(TAG, "BM1746 PLL write is not enabled (requested %.2f MHz)", frequency);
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
