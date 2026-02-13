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
#include "esp_event.h"
#include "config/system_config.h"

static const char *TAG = "SYS_CTRL";

// Level 10: Event Bus Definitions
ESP_EVENT_DEFINE_BASE(SYS_EVENT_BASE);

// Level 10: RTC Crash Recorder (Black Box)
RTC_NOINIT_ATTR static sys_diag_t rtc_diag;

static QueueHandle_t sys_queue = NULL;
static TaskHandle_t sys_task_handle = NULL;
static uint32_t last_mem_log_ms = 0;

static void log_system_health(void) {
    uint32_t free = esp_get_free_heap_size();
    uint32_t min_free = esp_get_minimum_free_heap_size();
    ESP_LOGI(TAG, "Heap Health - Free: %lu, Min-Ever-Free: %lu", free, min_free);
}

static void sys_task(void *arg) {
    // Subscribe to Watchdog
    esp_task_wdt_add(NULL);
    
    while (1) {
        esp_task_wdt_reset();
        
        uint32_t now = esp_timer_get_time() / 1000;
        if (now - last_mem_log_ms > MEM_MONITOR_INTERVAL_MS) {
            log_system_health();
            last_mem_log_ms = now;
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

esp_err_t sys_controller_init(void) {
    // Level 10: Check RTC Crash Recorder
    if (rtc_diag.magic == 0xDEADBEEF) {
        ESP_LOGE(TAG, "LAST BOOT CRASH DETECTED!");
        ESP_LOGE(TAG, "Error: %s (0x%X), Uptime: %lu ms", 
                 esp_err_to_name(rtc_diag.last_error), rtc_diag.last_error, rtc_diag.uptime_ms);
        rtc_diag.magic = 0; // Clear after reporting
    }

    // Level 10: Initialize Decoupled Event Bus
    CHECK_ESP(esp_event_loop_create_default(), TAG, "Event Loop Init Failed");

    // Initialize Sub-Modules (They will register themselves to the bus)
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
    // Level 10: Post to absolute event bus for decoupling
    return esp_event_post(SYS_EVENT_BASE, evt->id, evt, sizeof(sys_event_t), portMAX_DELAY);
}

void sys_controller_halt(esp_err_t reason) {
    ESP_LOGE(TAG, "FATAL SYSTEM HALT: %s (%d)", esp_err_to_name(reason), reason);
    
    // Level 10: Save state to Black Box (RTC)
    rtc_diag.magic = 0xDEADBEEF;
    rtc_diag.last_error = reason;
    rtc_diag.uptime_ms = esp_timer_get_time() / 1000;
    rtc_diag.reset_reason = esp_reset_reason();

    // Industrial safety: Bring motors and audio to a safe state
    sys_event_t halt_evt = { .id = SYS_EVENT_POWER_OFF };
    esp_event_post(SYS_EVENT_BASE, SYS_EVENT_POWER_OFF, &halt_evt, sizeof(sys_event_t), portMAX_DELAY);

    // Wait and Reboot
    ESP_LOGE(TAG, "System will reboot in 5 seconds...");
    vTaskDelay(pdMS_TO_TICKS(5000));
    esp_restart();
}
