#ifndef SYS_CONTROLLER_H
#define SYS_CONTROLLER_H

#include "esp_err.h"
#include "common/common_types.h"

/**
 * @brief Initialize System Controller, Queues, and Dependency Modules
 * @return ESP_OK on success
 */
esp_err_t sys_controller_init(void);

/**
 * @brief Send an event to the System Controller Queue
 * @param evt Pointer to event structure (copied to queue)
 * @return ESP_OK on success
 */
esp_err_t sys_controller_send_event(const sys_event_t *evt);

#endif // SYS_CONTROLLER_H
