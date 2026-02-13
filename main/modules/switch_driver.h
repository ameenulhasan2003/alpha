#ifndef SWITCH_DRIVER_H
#define SWITCH_DRIVER_H

#include "esp_err.h"

/**
 * @brief Initialize Switch Debouncing Task
 * @return ESP_OK on success
 */
esp_err_t switch_driver_init(void);

#endif // SWITCH_DRIVER_H
