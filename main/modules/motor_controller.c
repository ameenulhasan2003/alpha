#include "motor_controller.h"
#include "hal/hal_motor.h"
#include "config/system_config.h"
#include "common/error_defs.h"
#include "modules/sys_controller.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_task_wdt.h"

static const char *TAG = "MOTOR_CTRL";

typedef enum {
    MOTOR_STATE_IDLE,
    MOTOR_STATE_RUNNING
} motor_state_t;

typedef enum {
    MOTOR_SPEED_SLOW,
    MOTOR_SPEED_FAST
} motor_speed_t;

static struct {
    motor_state_t state;
    uint32_t current_duty;
    int64_t start_time;
    bool system_enabled;
    TaskHandle_t task_handle;
} motor_ctx;

static void load_speed_from_nvs(void) {
    nvs_handle_t nvs;
    if (nvs_open("motor", NVS_READONLY, &nvs) == ESP_OK) {
        if (nvs_get_u32(nvs, "speed", &motor_ctx.current_duty) != ESP_OK) {
            motor_ctx.current_duty = MOTOR_SLOW_DUTY; // Default
        }
        nvs_close(nvs);
    } else {
        motor_ctx.current_duty = MOTOR_SLOW_DUTY;
    }
    ESP_LOGI(TAG, "Motor Duty Loaded: %lu", motor_ctx.current_duty);
}

static void save_speed_to_nvs(uint32_t duty) {
    nvs_handle_t nvs;
    if (nvs_open("motor", NVS_READWRITE, &nvs) == ESP_OK) {
        nvs_set_u32(nvs, "speed", duty);
        nvs_commit(nvs);
        nvs_close(nvs);
    }
}

static void motor_task(void *arg) {
    // Subscribe to Watchdog
    esp_task_wdt_add(NULL);
    
    while (1) {
        esp_task_wdt_reset();
        if (motor_ctx.state == MOTOR_STATE_RUNNING) {
            int64_t now = esp_timer_get_time() / 1000;
            if (now - motor_ctx.start_time > MOTOR_RUN_TIME_MS) {
                // Prevent race: Send event instead of modifying state directly
                sys_event_t evt = { .id = SYS_EVENT_MOTOR_TIMEOUT };
                sys_controller_send_event(&evt);
                
                // Wait for state to change to avoid spamming events
                vTaskDelay(pdMS_TO_TICKS(100)); 
            }
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

static void motor_event_handler(void* arg, esp_event_base_t base, int32_t id, void* data) {
    xSemaphoreTake(NULL, 0); // No mutex needed for simple state here, but for consistency if expanded
    switch (id) {
        case SYS_EVENT_SWITCH_ON:
            motor_ctx.system_enabled = true;
            motor_ctx.state = MOTOR_STATE_RUNNING;
            motor_ctx.start_time = esp_timer_get_time() / 1000;
            hal_motor_set_speed(motor_ctx.current_duty);
            ESP_LOGI(TAG, "Motor START");
            break;

        case SYS_EVENT_SWITCH_OFF:
        case SYS_EVENT_MOTOR_TIMEOUT:
        case SYS_EVENT_POWER_OFF:
            motor_ctx.system_enabled = false;
            motor_ctx.state = MOTOR_STATE_IDLE;
            hal_motor_stop();
            ESP_LOGI(TAG, "Motor STOP");
            break;
    }
}

esp_err_t motor_controller_init(void) {
    CHECK_ESP(hal_motor_init(), TAG, "HAL Motor Init Failed");
    
    load_speed_from_nvs();
    motor_ctx.state = MOTOR_STATE_IDLE;
    motor_ctx.system_enabled = false;

    // Level 10 Hardening: Register to Decoupled Event Bus
    CHECK_ESP(esp_event_handler_instance_register(SYS_EVENT_BASE, ESP_EVENT_ANY_ID, motor_event_handler, NULL, NULL),
              TAG, "Event Handler Register Failed");

    BaseType_t xRet = xTaskCreate(motor_task, "motor_task", 2048, NULL, 5, &motor_ctx.task_handle);
    if (xRet != pdPASS) {
        ESP_LOGE(TAG, "Task Create Failed");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void motor_controller_update_speed(uint8_t speed_code) {
    uint32_t new_duty = motor_ctx.current_duty;
    
    // speed_code 1 -> Fast, 2 -> Slow (Matching Protocol)
    if (speed_code == 1) new_duty = MOTOR_FAST_DUTY;
    else if (speed_code == 2) new_duty = MOTOR_SLOW_DUTY;
    
    if (new_duty != motor_ctx.current_duty) {
        motor_ctx.current_duty = new_duty;
        save_speed_to_nvs(new_duty);
        ESP_LOGI(TAG, "Motor Speed Updated: %lu", new_duty);
    }
}
