#ifndef QA_LOG_H
#define QA_LOG_H

#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Set to 1 to enable QA logging, 0 to disable without removing
#define FW_QA_LOGGING 1

#if FW_QA_LOGGING
    #define QA_LOGI(tag, format, ...) ESP_LOGI(tag, "[QA] " format, ##__VA_ARGS__)
    #define QA_LOGW(tag, format, ...) ESP_LOGW(tag, "[QA] " format, ##__VA_ARGS__)
    #define QA_LOGE(tag, format, ...) ESP_LOGE(tag, "[QA] " format, ##__VA_ARGS__)
#else
    #define QA_LOGI(tag, format, ...)
    #define QA_LOGW(tag, format, ...)
    #define QA_LOGE(tag, format, ...)
#endif

static inline void qa_log_heap_snapshot(const char* context) {
#if FW_QA_LOGGING
    uint32_t free_heap = esp_get_free_heap_size();
    uint32_t min_free = esp_get_minimum_free_heap_size();
    QA_LOGI("QA_MEM", "[%s] Free Heap: %lu | Min Free: %lu", context, (unsigned long)free_heap, (unsigned long)min_free);
#endif
}

static inline void qa_log_stack_watermark(const char* task_name, const char* point) {
#if FW_QA_LOGGING
    UBaseType_t hwm = uxTaskGetStackHighWaterMark(NULL);
    QA_LOGI("QA_MEM", "[%s] %s Stack HWM: %u words", task_name, point, (unsigned int)hwm);
#endif
}

#endif // QA_LOG_H
