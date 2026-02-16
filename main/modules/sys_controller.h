/**
 * @file sys_controller.h
 * @brief Central event dispatcher and system health monitoring.
 */

#ifndef SYS_CONTROLLER_H
#define SYS_CONTROLLER_H

#include "esp_err.h"
#include "esp_event.h"
#include "common/common_types.h"

// Level 10 Hardening: Event Base Declaration
ESP_EVENT_DECLARE_BASE(SYS_EVENT_BASE);

/**
 * @brief Initialize the System Controller.
 * 
 * Creates the main event queue, starts the system task, and initializes
 * all downstream modules (Audio, Motor).
 * 
 * @return 
 *    - ESP_OK: Success
 *    - ESP_ERR_NO_MEM: Queue or Task creation failed
 *    - Others: Error from sub-module initialization
 */
esp_err_t sys_controller_init(void);

/**
 * @brief Asynchronously send an event to the system controller.
 * 
 * This function is thread-safe and can be called from any task or ISR
 * (though currently optimized for tasks).
 * 
 * @param evt Pointer to the event structure to be dispatched.
 * @return 
 *    - ESP_OK: Event queued successfully
 *    - ESP_FAIL: Queue full or not initialized
 */
esp_err_t sys_controller_send_event(const sys_event_t *evt);

/**
 * @brief Enter a safe "Halt" state after a fatal error.
 * 
 * Logs the reason, stops critical tasks (if possible), and enters an 
 * infinite loop or performs a delayed reboot.
 * 
 * @param reason The error code that caused the fatal failure.
 */
void sys_controller_halt(esp_err_t reason);

/**
 * @brief Get the current system state.
 * 
 * @return Current system state (sys_state_t)
 */
sys_state_t sys_controller_get_state(void);

#endif // SYS_CONTROLLER_H
