#ifndef ERROR_DEFS_H
#define ERROR_DEFS_H

#include "esp_log.h"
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
