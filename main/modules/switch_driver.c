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
    bool last_state = true; // Assume Switch Off (High) initially

    while (1) {
        bool current_state = hal_gpio_read_switch(); // True if ON

        if (current_state != last_state) {
            ESP_LOGI(TAG, "Switch State Changed: %s", current_state ? "ON" : "OFF");
            
            sys_event_t evt = {
                .id = current_state ? SYS_EVENT_SWITCH_ON : SYS_EVENT_SWITCH_OFF,
                .data = NULL,
                .len = 0
            };
            sys_controller_send_event(&evt);

            last_state = current_state;
        }
        
        vTaskDelay(pdMS_TO_TICKS(SWITCH_DEBOUNCE_MS)); // Industrial Debounce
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
