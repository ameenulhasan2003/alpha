/**
 * @file ota_manager.h
 * @brief OTA management for BLE firmware updates.
 */

#ifndef OTA_MANAGER_H
#define OTA_MANAGER_H

#include "esp_err.h"
#include <stdint.h>
#include <stddef.h>

#include "common/common_types.h"

#define OTA_TIMEOUT_MS         10000
#define MIN_FREE_HEAP_BYTES    (20 * 1024)

/**
 * @brief OTA State Machine
 */
typedef enum {
    OTA_IDLE,
    OTA_STARTING,
    OTA_RECEIVING,
    OTA_FINALIZING,
    OTA_COMPLETE,
    OTA_ABORTED
} ota_state_t;

/**
 * @brief Handle OTA events from the system event queue.
 * 
 * @param evt Pointer to the system event.
 */
void ota_manager_handle_event(const sys_event_t *evt);

/**
 * @brief Get the current OTA state.
 * 
 * @return Current ota_state_t
 */
ota_state_t ota_manager_get_state(void);

#endif // OTA_MANAGER_H
