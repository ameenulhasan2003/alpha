/**
 * @file motor_controller.c
 * @brief Motor Controller - Speed Management and Timeout Monitoring
 * 
 * Architecture:
 * -------------
 * - Task Details: motor_task, Priority 5, Stack 2048 bytes
 * - Role: Motor timeout monitoring, event handling
 * 
 * Mutex Ownership:
 * ----------------
 * - motor_ctx.mutex protects: state, current_duty, start_time, system_enabled
 * - Taken in: event handlers, speed updates, timeout checks
 * 
 * NVS Persistence:
 * ----------------
 * - Namespace: "motor"
 * - Key: "speed"
 * - Value: current_duty (uint32_t)
 * - Saved on every speed change
 * 
 * Timeout Mechanism:
 * ------------------
 * - motor_task polls every 20ms
 * - Checks elapsed time against MOTOR_RUN_TIME_MS (1000ms)
 * - Sends SYS_EVENT_MOTOR_TIMEOUT to sys_controller
 * - Waits 100ms after sending event to avoid spam
 */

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
#include "common/qa_log.h"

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
    SemaphoreHandle_t mutex;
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
    qa_log_stack_watermark("motor_task", "Start");
    // Subscribe to Watchdog
    esp_task_wdt_add(NULL);
    
    while (1) {
        esp_task_wdt_reset();
        xSemaphoreTake(motor_ctx.mutex, portMAX_DELAY);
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
        xSemaphoreGive(motor_ctx.mutex);
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    qa_log_stack_watermark("motor_task", "Exit");
}

void motor_controller_handle_event(sys_event_t *evt) {
    configASSERT(evt != NULL);
    xSemaphoreTake(motor_ctx.mutex, portMAX_DELAY);
    switch (evt->id) {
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
        
        default:
            break;
    }
    xSemaphoreGive(motor_ctx.mutex);
}

esp_err_t motor_controller_init(void) {
    motor_ctx.mutex = xSemaphoreCreateMutex();
    if (!motor_ctx.mutex) return ESP_ERR_NO_MEM;

    CHECK_ESP(hal_motor_init(), TAG, "HAL Motor Init Failed");
    
    load_speed_from_nvs();
    motor_ctx.state = MOTOR_STATE_IDLE;
    motor_ctx.system_enabled = false;

    BaseType_t xRet = xTaskCreate(motor_task, "motor_task", 2048, NULL, 5, &motor_ctx.task_handle);
    if (xRet != pdPASS) {
        ESP_LOGE(TAG, "Task Create Failed");
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

void motor_controller_update_speed(uint8_t speed_code) {
    xSemaphoreTake(motor_ctx.mutex, portMAX_DELAY);
    uint32_t new_duty = motor_ctx.current_duty;
    
    // speed_code 1 -> Fast, 2 -> Slow (Matching Protocol)
    if (speed_code == 1) {
        new_duty = MOTOR_FAST_DUTY;
        QA_LOGI("FW-MOT-001", "Motor FAST, PWM=%d", (int)new_duty);
    }
    else if (speed_code == 2) {
        new_duty = MOTOR_SLOW_DUTY;
        QA_LOGI("FW-MOT-002", "Motor SLOW, PWM=%d", (int)new_duty);
    }
    else {
        QA_LOGW("FW-MOT-003", "Invalid motor command=%d", speed_code);
    }
    
    if (new_duty != motor_ctx.current_duty) {
        motor_ctx.current_duty = new_duty;
        save_speed_to_nvs(new_duty);
        ESP_LOGI(TAG, "Motor Speed Updated: %lu", new_duty);
    }
    xSemaphoreGive(motor_ctx.mutex);
}
uint32_t motor_controller_get_current_duty(void) {
    uint32_t duty;
    xSemaphoreTake(motor_ctx.mutex, portMAX_DELAY);
    duty = motor_ctx.current_duty;
    xSemaphoreGive(motor_ctx.mutex);
    return duty;
}

void motor_controller_save_speed(uint32_t duty) {
    xSemaphoreTake(motor_ctx.mutex, portMAX_DELAY);
    motor_ctx.current_duty = duty;
    save_speed_to_nvs(duty);
    xSemaphoreGive(motor_ctx.mutex);
}
