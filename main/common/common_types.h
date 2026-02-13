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

#endif // COMMON_TYPES_H
