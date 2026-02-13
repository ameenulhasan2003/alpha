#ifndef HAL_I2S_H
#define HAL_I2S_H

#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>

/**
 * @brief Initialize I2S for audio playback
 * @return ESP_OK on success
 */
esp_err_t hal_i2s_init(void);

/**
 * @brief Write audio samples to I2S DMA
 * @param buffer Pointer to audio data (int16_t samples)
 * @param size Size of data in bytes
 * @param bytes_written Pointer to store actual bytes written
 * @return ESP_OK on success
 */
esp_err_t hal_i2s_write(const void *buffer, size_t size, size_t *bytes_written);

/**
 * @brief Zero out the DMA buffer (silence)
 */
esp_err_t hal_i2s_zero_dma(void);

#endif // HAL_I2S_H
