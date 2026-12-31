#include "w5500_probe.h"

#include "driver/spi_master.h"
#include "esp_log.h"

static const char * TAG = "w5500";

#define W5500_VERSION_REG 0x0039
#define W5500_EXPECTED_VERSION 0x04
#define W5500_SPI_CLOCK_HZ 2000000

esp_err_t w5500_probe(const EthPins * pins)
{
    if (pins == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    spi_bus_config_t bus_config = {
        .mosi_io_num = pins->mosi,
        .miso_io_num = pins->miso,
        .sclk_io_num = pins->sclk,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = 64,
    };

    esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus_config, SPI_DMA_CH_AUTO);
    if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
        ESP_LOGE(TAG, "spi_bus_initialize failed: %s", esp_err_to_name(err));
        return err;
    }

    spi_device_interface_config_t device_config = {
        .command_bits = 16,
        .address_bits = 8,
        .mode = 0,
        .clock_speed_hz = W5500_SPI_CLOCK_HZ,
        .spics_io_num = pins->cs,
        .queue_size = 1,
    };

    spi_device_handle_t device = NULL;
    err = spi_bus_add_device(SPI2_HOST, &device_config, &device);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_add_device failed: %s", esp_err_to_name(err));
        return err;
    }

    spi_transaction_t transaction = {
        .cmd = W5500_VERSION_REG,
        .addr = 0x00,
        .length = 8,
        .rxlength = 8,
        .flags = SPI_TRANS_USE_RXDATA,
    };
    err = spi_device_transmit(device, &transaction);
    spi_bus_remove_device(device);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "W5500 version read failed: %s", esp_err_to_name(err));
        return err;
    }

    uint8_t version = transaction.rx_data[0];
    if (version != W5500_EXPECTED_VERSION) {
        ESP_LOGW(TAG, "W5500 version mismatched, expected 0x%02x, got 0x%02x", W5500_EXPECTED_VERSION, version);
        return ESP_ERR_NOT_FOUND;
    }

    ESP_LOGI(TAG, "W5500 hardware detected (MOSI %d MISO %d SCLK %d CS %d)",
             pins->mosi, pins->miso, pins->sclk, pins->cs);
    return ESP_OK;
}
