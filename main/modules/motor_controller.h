/**
 * @file motor_controller.h
 * @brief Logic for motor speed control, state persistence and timeout management.
 */

#ifndef MOTOR_CONTROLLER_H
#define MOTOR_CONTROLLER_H

#include "esp_err.h"
#include "common/common_types.h"
#include <stdint.h>

/**
 * @brief Initialize the Motor Controller and Task.
 * 
 * Loads previous speed from NVS and starts the background task for 
 * timeout management.
 * 
 * @return 
 *    - ESP_OK: Success
 *    - ESP_ERR_NO_MEM: Task creation failed
 *    - Others: Hardware init failure
 */
esp_err_t motor_controller_init(void);

/**
 * @brief Update and persist the motor speed.
 * 
 * @param speed_code 1 for Fast, 2 for Slow. Other values are ignored.
 */
void motor_controller_update_speed(uint8_t speed_code);

/**
 * @brief Handle system events (switch ON/OFF, timeout)
 * @param evt pointer to system event
 */
void motor_controller_handle_event(sys_event_t *evt);

#endif // MOTOR_CONTROLLER_H
