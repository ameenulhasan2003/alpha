#include "hal_i2s.h"
#include "config/system_config.h"
#include "driver/i2s.h"
#include "common/error_defs.h"

static const char *TAG = "HAL_I2S";

esp_err_t hal_i2s_init(void)
{
    i2s_config_t cfg = {
        .mode = I2S_MODE_MASTER | I2S_MODE_TX,
        .sample_rate = AUDIO_SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .dma_buf_count = 8,
        .dma_buf_len = 1024,
        .use_apll = false,
        .tx_desc_auto_clear = true
    };

    i2s_pin_config_t pins = {
        .bck_io_num = I2S_BCLK_PIN,
        .ws_io_num = I2S_WS_PIN,
        .data_out_num = I2S_DOUT_PIN,
        .data_in_num = -1
    };

    CHECK_ESP(i2s_driver_install(I2S_PORT_NUM, &cfg, 0, NULL), TAG, "I2S Driver Install Failed");
    CHECK_ESP(i2s_set_pin(I2S_PORT_NUM, &pins), TAG, "I2S Pin Config Failed");
    CHECK_ESP(i2s_zero_dma_buffer(I2S_PORT_NUM), TAG, "I2S Zero DMA Failed");

    return ESP_OK;
}

esp_err_t hal_i2s_write(const void *buffer, size_t size, size_t *bytes_written)
{
    return i2s_write(I2S_PORT_NUM, buffer, size, bytes_written, portMAX_DELAY);
}

esp_err_t hal_i2s_zero_dma(void)
{
    return i2s_zero_dma_buffer(I2S_PORT_NUM);
}
