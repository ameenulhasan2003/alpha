#include "sys_controller.h"
#include "modules/audio_manager.h"
#include "modules/motor_controller.h"
#include "common/error_defs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"

static const char *TAG = "SYS_CTRL";

static QueueHandle_t sys_queue = NULL;

static void sys_task(void *arg) {
    sys_event_t evt;
    
    while (1) {
        if (xQueueReceive(sys_queue, &evt, portMAX_DELAY)) {
            ESP_LOGI(TAG, "Event Received: %d", evt.id);
            
            // Dispatch to modules
            // Note: Modules handle their own state logic based on events
            audio_manager_handle_event(&evt);
            motor_controller_handle_event(&evt);
            
            // Free data if allocated (not used in current simplified events, but good practice)
            if (evt.data && evt.len > 0) {
                // free(evt.data); // Uncomment if we allocate dynamic data
            }
        }
    }
}

esp_err_t sys_controller_init(void) {
    sys_queue = xQueueCreate(10, sizeof(sys_event_t));
    CHECK_NULL(sys_queue, TAG, "Queue Create Failed");

    // Initialize Sub-Modules
    CHECK_ESP(audio_manager_init(), TAG, "Audio Init Failed");
    CHECK_ESP(motor_controller_init(), TAG, "Motor Init Failed");
    // Switch driver init is called separately or here? 
    // Usually main calls init for drivers. Let's assume main calls everything or sys calls everything.
    // Logic: Switch driver sends TO sys_queue, so sys_queue must exist first.
    
    xTaskCreate(sys_task, "sys_task", 4096, NULL, 5, NULL);
    
    return ESP_OK;
}

esp_err_t sys_controller_send_event(const sys_event_t *evt) {
    if (!sys_queue) return ESP_FAIL;
    if (xQueueSend(sys_queue, evt, 0) != pdTRUE) {
        ESP_LOGW(TAG, "Queue Full");
        return ESP_FAIL;
    }
    return ESP_OK;
}
