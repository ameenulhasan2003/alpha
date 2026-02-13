#ifndef HAL_GPIO_H
#define HAL_GPIO_H

#include <stdbool.h>
#include "esp_err.h"

/**
 * @brief Initialize GPIOs for Switch and Amplifier Control
 * @return ESP_OK on success
 */
esp_err_t hal_gpio_init(void);

/**
 * @brief Read the switch state
 * @return true if Switch is ON (physically low due to pullup), false otherwise
 */
bool hal_gpio_read_switch(void);

/**
 * @brief Control Amplifier Shutdown Pin
 * @param enable true to Enable (High), false to Shutdown (Low)
 */
void hal_gpio_set_amp(bool enable);

#endif // HAL_GPIO_H
