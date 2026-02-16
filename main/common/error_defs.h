#ifndef ERROR_DEFS_H
#define ERROR_DEFS_H

#include "esp_log.h"
/**
 * @file error_defs.h
 * @brief Error handling macros and error escalation strategy.
 * 
 * Error Handling Strategy:
 * ------------------------
 * 
 * Fatal Errors (Init Failures):
 *   - NVS init failure, queue creation failure, task creation failure
 *   - Action: Call sys_controller_halt() -> log error -> reboot after 5s
 *   - Rationale: System cannot operate without these resources
 * 
 * Runtime Errors (Operational):
 *   - Queue full, file I/O errors, BLE packet drops
 *   - Action: Log warning (ESP_LOGW), continue operation
 *   - Rationale: Transient errors, system can recover
 * 
 * Hardware Errors (Peripheral):
 *   - I2S underrun, GPIO configuration issues
 *   - Action: Log error (ESP_LOGE), best-effort operation
 *   - Rationale: Logged for debugging, not escalated
 */
#include "esp_err.h"

// Uniform Error Check Macros (Now with automatic return/fail-fast)
#define CHECK_ESP(x, tag, msg) do { \
    esp_err_t __err_rc = (x); \
    if (__err_rc != ESP_OK) { \
        ESP_LOGE(tag, "%s: %s (%d)", msg, esp_err_to_name(__err_rc), __err_rc); \
        return __err_rc; \
    } \
} while(0)

#define CHECK_NULL(x, tag, msg) do { \
    if ((x) == NULL) { \
        ESP_LOGE(tag, "%s: NULL POINTER", msg); \
        return ESP_ERR_NO_MEM; \
    } \
} while(0)

#endif // ERROR_DEFS_H
