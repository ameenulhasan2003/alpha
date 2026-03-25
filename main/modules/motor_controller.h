/**
 * @file motor_controller.h
 * @brief Motor control, speed management, and timeout monitoring.
 * 
 * Motor State Machine:
 * --------------------
 * States:
 *   - MOTOR_STATE_IDLE: Motor stopped
 *   - MOTOR_STATE_RUNNING: Motor active with timeout monitoring
 * 
 * Transitions:
 *   IDLE -> RUNNING: On SWITCH_ON event
 *   RUNNING -> IDLE: On SWITCH_OFF, MOTOR_TIMEOUT, or POWER_OFF event
 * 
 * Speed Codes (from BLE):
 * -----------------------
 *   - Code 1: FAST (800 duty cycle)
 *   - Code 2: SLOW (300 duty cycle)
 * 
 * Timeout Mechanism:
 * ------------------
 *   - Runtime: 1000ms (MOTOR_RUN_TIME_MS)
 *   - Monitored by motor_task polling every 20ms
 *   - Sends SYS_EVENT_MOTOR_TIMEOUT to sys_controller on expiry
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
 *    - ESP_OK: Success
 *    - ESP_ERR_NO_MEM: Task creation failed
 */
esp_err_t motor_controller_init(void);

uint32_t motor_controller_get_current_duty(void);

/**
 * @brief Update and persist the motor speed based on a code.
 * @param speed_code 1 for Fast, 2 for Slow.
 */
void motor_controller_update_speed(uint8_t speed_code);

/**
 * @brief Save a specific duty cycle to NVS.
 * @param duty The duty to persist.
 */
void motor_controller_save_speed(uint32_t duty);

/**
 * @brief Handle system events (switch ON/OFF, timeout)
 * @param evt pointer to system event
 */
void motor_controller_handle_event(sys_event_t *evt);

#endif // MOTOR_CONTROLLER_H
