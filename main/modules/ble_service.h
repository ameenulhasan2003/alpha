/**
 * @file ble_service.h
 * @brief Bluetooth Low Energy (BLE) initialization and protocol management.
 */

#ifndef BLE_SERVICE_H
#define BLE_SERVICE_H

#include "esp_err.h"

/**
 * @brief Initialize the BLE Stack, including GAP and GATTS profile registration.
 * 
 * Sets up the Bluetooth controller, Bluedroid host, and registers callbacks.
 * Also initializes the internal processing task and advertising parameters.
 * 
 * @return 
 *    - ESP_OK: Success
 *    - ESP_ERR_NO_MEM: Memory allocation failed for queue or task
 *    - Others: Error code from ESP-IDF BLE stack
 */
esp_err_t ble_service_init(void);

#endif // BLE_SERVICE_H
