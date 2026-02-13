#ifndef BLE_SERVICE_H
#define BLE_SERVICE_H

#include "esp_err.h"

/**
 * @brief Initialize BLE Stack (GAP + GATT)
 * @return ESP_OK on success
 */
esp_err_t ble_service_init(void);

#endif // BLE_SERVICE_H
