/**
 * @file ble_service.h
 * @brief Bluetooth Low Energy (BLE) initialization and protocol management.
 * 
 * BLE Protocol State Machine:
 * ---------------------------
 * States:
 *   - BLE_PROTO_IDLE: Waiting for data
 *   - BLE_PROTO_UPLOADING: Receiving audio data chunks
 *   - BLE_PROTO_COMMAND: Processing motor command
 * 
 * Transitions:
 *   IDLE -> UPLOADING: On audio packet with WAV header (type=0x01, data[0]='R', data[1]='I')
 *   UPLOADING -> IDLE: On motor packet (type=0x03) or timeout (5 seconds)
 *   IDLE -> COMMAND: On motor packet (type=0x03)
 *   COMMAND -> IDLE: Immediately after processing
 * 
 * Packet Format:
 *   [type:1 byte][reserved:3 bytes][length:2 bytes][data:N bytes]
 *   - Audio packet: type=0x01, data contains WAV data
 *   - Motor packet: type=0x03, data[0] contains speed code (1=fast, 2=slow)
 * 
 * BLE UUIDs:
 *   - Service UUID: 0x00FF
 *   - Characteristic UUID: 0xFF01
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
