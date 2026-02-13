/**
 * @file switch_driver.h
 * @brief Hardware-independent driver for processing switch inputs with debouncing.
 */

#ifndef SWITCH_DRIVER_H
#define SWITCH_DRIVER_H

#include "esp_err.h"

/**
 * @brief Initialize the switch input driver and debouncing task.
 * 
 * @return 
 *    - ESP_OK: Success
 *    - ESP_ERR_NO_MEM: Task creation failed
 *    - Others: GPIO init failure
 */
esp_err_t switch_driver_init(void);

#endif // SWITCH_DRIVER_H
