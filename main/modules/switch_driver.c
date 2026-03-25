#include "switch_driver.h"
#include "hal/hal_gpio.h"
#include "config/system_config.h"
#include "modules/sys_controller.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "common/error_defs.h"
#include "common/qa_log.h"

static const char *TAG = "SWITCH_DRV";

static void switch_task(void *arg)
{
    bool last_state = hal_gpio_read_switch();
    uint8_t toggle_count = 0;
    uint32_t first_toggle_ms = 0;
    const uint32_t toggle_window_ms = 30000; // 30 second window for entire sequence

    ESP_LOGI(TAG, "Initial Switch State: %s (Raw Level: %d)", 
             last_state ? "ON" : "OFF", gpio_get_level(SWITCH_INPUT_PIN));

    while (1) {
        bool current_state = hal_gpio_read_switch();
        uint32_t now = xTaskGetTickCount() * portTICK_PERIOD_MS;

        // Check for state change
        if (current_state != last_state) {
            ESP_LOGI(TAG, "Switch State Changed: %s", current_state ? "ON" : "OFF");
            
            // Basic system event
            sys_event_t evt = {
                .id = current_state ? SYS_EVENT_SWITCH_ON : SYS_EVENT_SWITCH_OFF,
            };
            sys_controller_send_event(&evt);

            // Toggle Sequence Logic
            // We count "cycles" (OFF -> ON transitions)
            if (current_state == true) { 
                // If we have an active sequence, check if 30s window has expired
                if (toggle_count > 0 && (now - first_toggle_ms > toggle_window_ms)) {
                    // Window expired - restart the sequence from scratch
                    ESP_LOGW(TAG, "Reset Sequence EXPIRED (took >30s). Restarting...");
                    toggle_count = 0;
                }
                
                // Start a new sequence or continue
                if (toggle_count == 0) {
                    toggle_count = 1;
                    first_toggle_ms = now; // Record the start time of this sequence
                    ESP_LOGI(TAG, "Reset Sequence Started (1/8) - 30s window active");
                } else {
                    toggle_count++;
                    uint32_t elapsed = now - first_toggle_ms;
                    ESP_LOGI(TAG, "Reset Sequence Progress: %d/8 (%.1fs elapsed)", 
                             toggle_count, (float)elapsed / 1000.0f);
                }

                if (toggle_count >= 8) {
                    ESP_LOGW(TAG, "8 Successive Toggles Detected within 30s! Triggering Nuclear Reset...");
                    QA_LOGW(TAG, "[FW-INP-001] Physical Reset Triggered via 8-toggle sequence");
                    
                    sys_event_t reset_evt = { .id = SYS_EVENT_RESET_OWNER };
                    sys_controller_send_event(&reset_evt);
                    
                    toggle_count = 0; // Reset for after reboot (though we reboot anyway)
                }
            }
            
            last_state = current_state;
        }

        vTaskDelay(pdMS_TO_TICKS(SWITCH_DEBOUNCE_MS));
    }
}

esp_err_t switch_driver_init(void)
{
    CHECK_ESP(hal_gpio_init(), TAG, "GPIO Init Failed");

    BaseType_t res = xTaskCreate(switch_task, "switch_task", 4096, NULL, 5, NULL);
    if (res != pdPASS) {
        ESP_LOGE(TAG, "Task Creation Failed");
        return ESP_FAIL;
    }
    return ESP_OK;
}
