#ifndef HAL_MOTOR_H
#define HAL_MOTOR_H

#include "esp_err.h"
#include <stdint.h>

/**
 * @brief Initialize Motor PWM (LEDC)
 * @return ESP_OK on success
 */
esp_err_t hal_motor_init(void);

/**
 * @brief Set Motor Speed (Duty Cycle)
 * @param duty Duty cycle value (e.g. 300 or 800)
 */
void hal_motor_set_speed(uint32_t duty);

/**
 * @brief Stop Motor (0 Duty)
 */
void hal_motor_stop(void);

#endif // HAL_MOTOR_H
