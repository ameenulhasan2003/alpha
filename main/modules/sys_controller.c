#include "sys_controller.h"
#include "modules/audio_manager.h"
#include "modules/motor_controller.h"
#include "common/error_defs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_heap_caps.h"

#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "config/system_config.h"

static const char *TAG = "SYS_CTRL";

static QueueHandle_t sys_queue = NULL;
static TaskHandle_t sys_task_handle = NULL;
static uint32_t last_mem_log_ms = 0;

static void log_system_health(void) {
    uint32_t free = esp_get_free_heap_size();
    uint32_t min_free = esp_get_minimum_free_heap_size();
    ESP_LOGI(TAG, "Heap Health - Free: %lu, Min-Ever-Free: %lu", free, min_free);
}

static void sys_task(void *arg) {
    sys_event_t evt;
    
    // Subscribe to Watchdog
    esp_task_wdt_add(NULL);
    
    while (1) {
        esp_task_wdt_reset();
        
        uint32_t now = esp_timer_get_time() / 1000;
        if (now - last_mem_log_ms > MEM_MONITOR_INTERVAL_MS) {
            log_system_health();
            last_mem_log_ms = now;
        }

        if (xQueueReceive(sys_queue, &evt, pdMS_TO_TICKS(1000))) {
            ESP_LOGI(TAG, "Event Received: %d", evt.id);
            
            // Dispatch to modules
            audio_manager_handle_event(&evt);
            motor_controller_handle_event(&evt);
        }
    }
}

esp_err_t sys_controller_init(void) {
    sys_queue = xQueueCreate(10, sizeof(sys_event_t));
    CHECK_NULL(sys_queue, TAG, "Queue Create Failed");

    // Initialize Sub-Modules
    CHECK_ESP(audio_manager_init(), TAG, "Audio Init Failed");
    CHECK_ESP(motor_controller_init(), TAG, "Motor Init Failed");
    
    BaseType_t xRet = xTaskCreate(sys_task, "sys_task", 4096, NULL, 5, &sys_task_handle);
    if (xRet != pdPASS) {
        ESP_LOGE(TAG, "Task Create Failed");
        return ESP_ERR_NO_MEM;
    }
    
    return ESP_OK;
}

esp_err_t sys_controller_send_event(const sys_event_t *evt) {
    configASSERT(evt != NULL);
    if (!sys_queue) return ESP_ERR_INVALID_STATE;
    if (xQueueSend(sys_queue, evt, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Queue Full - Event Dropped");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void sys_controller_halt(esp_err_t reason) {
    ESP_LOGE(TAG, "FATAL SYSTEM HALT: %s (%d)", esp_err_to_name(reason), reason);
    
    // Industrial safety: Bring motors and audio to a safe state
    sys_event_t halt_evt = { .id = SYS_EVENT_POWER_OFF };
    audio_manager_handle_event(&halt_evt);
    motor_controller_handle_event(&halt_evt);

    // Wait and Reboot
    ESP_LOGE(TAG, "System will reboot in 5 seconds...");
    vTaskDelay(pdMS_TO_TICKS(5000));
    esp_restart();
}
