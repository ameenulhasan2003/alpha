#ifndef COMMON_TYPES_H
#define COMMON_TYPES_H

#include <stdint.h>
#include <stdbool.h>

// System Events for Module Communication
typedef enum {
    SYS_EVENT_NONE = 0,
    SYS_EVENT_SWITCH_ON,
    SYS_EVENT_SWITCH_OFF,
    SYS_EVENT_BLE_DATA_AUDIO,
    SYS_EVENT_BLE_DATA_MOTOR,
    SYS_EVENT_MOTOR_TIMEOUT,
    SYS_EVENT_POWER_OFF
} sys_event_id_t;

typedef struct {
    sys_event_id_t id;
    void *data;
    uint32_t len;
} sys_event_t;

/**
 * @brief System Diagnostic structure for level 10 hardening.
 * Stored in RTC memory to survive software resets.
 */
typedef struct {
    uint32_t magic;         // 0xDEADBEEF for validation
    uint32_t reset_reason;  // esp_reset_reason_t
    esp_err_t last_error;   // Last recorded fatal error
    uint32_t uptime_ms;     // Uptime at point of failure
} sys_diag_t;

#endif // COMMON_TYPES_H
