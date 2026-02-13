#ifndef MOTOR_CONTROLLER_H
#define MOTOR_CONTROLLER_H

#include "esp_err.h"
#include "common/common_types.h"
#include <stdint.h>

/**
 * @brief Initialize Motor Controller
 * @return ESP_OK on success
 */
esp_err_t motor_controller_init(void);

/**
 * @brief Handle Events for Motor
 * @param evt System event
 */
void motor_controller_handle_event(sys_event_t *evt);

/**
 * @brief Update Motor Speed Configuration (Persistent)
 * @param speed_code 1=Fast, 2=Slow, Other=Ignore
 */
void motor_controller_update_speed(uint8_t speed_code);

#endif // MOTOR_CONTROLLER_H
