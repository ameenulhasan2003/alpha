#ifndef HAL_LED_H
#define HAL_LED_H

#include "esp_err.h"
#include <stdint.h>

/**
 * @brief Initialize LED Strip (RMT)
 * @return ESP_OK on success
 */
esp_err_t hal_led_init(void);

/**
 * @brief Set pixel color
 * @param index Pixel index (0 to LED_COUNT-1)
 * @param r Red (0-255)
 * @param g Green (0-255)
 * @param b Blue (0-255)
 */
esp_err_t hal_led_set_pixel(uint32_t index, uint32_t r, uint32_t g, uint32_t b);

/**
 * @brief Push changes to the strip
 */
esp_err_t hal_led_refresh(void);

/**
 * @brief Clear all LEDs (Off)
 */
esp_err_t hal_led_clear(void);

#endif // HAL_LED_H
