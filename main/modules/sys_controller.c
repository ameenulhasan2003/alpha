/**
 * @file sys_controller.c
 * @brief System Controller - Central Event Dispatcher and Health Monitor
 * 
 * Architecture:
 * -------------
 * - Queue Ownership: sys_queue (10 events) owned by sys_controller
 * - Task Details: sys_task, Priority 5, Stack 4096 bytes
 * - Role: Event dispatching, system health monitoring, state management
 * 
 * Concurrency:
 * ------------
 * - sys_queue is thread-safe, accessed from multiple tasks
 * - State transitions only performed by sys_controller
 * - Events dispatched to audio_manager and motor_controller
 * 
 * State Machine:
 * --------------
 * - BOOT -> READY: After successful initialization
 * - READY -> ACTIVE: On first SWITCH_ON event
 * - ACTIVE -> READY: On SWITCH_OFF event (implicit via module behavior)
 * - ANY -> HALT: On fatal error
 */

#include "sys_controller.h"
#include "modules/audio_manager.h"
#include "modules/motor_controller.h"
#include "modules/ota_manager.h"
#include "common/error_defs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_heap_caps.h"

#include "esp_task_wdt.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "config/system_config.h"
#include "common/qa_log.h"
#include "esp_gap_ble_api.h"
#include "nvs_flash.h"

static const char *TAG = "SYS_CTRL";

static QueueHandle_t sys_queue = NULL;
static TaskHandle_t sys_task_handle = NULL;
static uint32_t last_mem_log_ms = 0;
static sys_state_t current_state = SYS_STATE_BOOT;

static void log_system_health(void) {
    uint32_t free = esp_get_free_heap_size();
    uint32_t min_free = esp_get_minimum_free_heap_size();
    ESP_LOGI(TAG, "Heap Health - Free: %lu, Min-Ever-Free: %lu", free, min_free);
}

static void sys_task(void *arg) {
    qa_log_stack_watermark("sys_task", "Start");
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
            
            switch (evt.id) {
            case SYS_EVENT_SWITCH_ON:
                if (current_state == SYS_STATE_READY) {
                    current_state = SYS_STATE_ACTIVE;
                    ESP_LOGI(TAG, "State Transition: READY -> ACTIVE");
                }
                break;
            case SYS_EVENT_SWITCH_OFF:
                if (current_state == SYS_STATE_ACTIVE) {
                    current_state = SYS_STATE_READY;
                    ESP_LOGI(TAG, "State Transition: ACTIVE -> READY");
                }
                break;
            case SYS_EVENT_RESET_OWNER:
                ESP_LOGW(TAG, "OWNERSHIP RESET TRIGGERED");
                QA_LOGW(TAG, "[FW-OWN-001] Erasing all bonding information");
                
                // 1. Backup crucial settings
                uint32_t current_duty = motor_controller_get_current_duty();
                ESP_LOGI(TAG, "Backing up motor speed: %lu", current_duty);

                // 2. Surgical erase of BLE bonds
                int dev_num = esp_ble_get_bond_device_num();
                if (dev_num > 0) {
                    esp_ble_bond_dev_t *dev_list = (esp_ble_bond_dev_t *)malloc(sizeof(esp_ble_bond_dev_t) * dev_num);
                    if (dev_list) {
                        if (esp_ble_get_bond_device_list(&dev_num, dev_list) == ESP_OK) {
                            for (int i = 0; i < dev_num; i++) {
                                esp_ble_remove_bond_device(dev_list[i].bd_addr);
                            }
                        }
                        free(dev_list);
                    }
                }
                
                // 3. "Nuclear" erase of NVS to guarantee no keys survive
                ESP_LOGW(TAG, "Exhaustive NVS erase in progress...");
                nvs_flash_erase();
                
                // 4. Restore crucial settings to fresh NVS
                ESP_LOGI(TAG, "Restoring motor speed: %lu", current_duty);
                nvs_flash_init(); // Re-init so we can write
                motor_controller_save_speed(current_duty);
                
                ESP_LOGW(TAG, "System will reboot to enter PAIRING_MODE...");
                vTaskDelay(pdMS_TO_TICKS(1500));
                esp_restart();
                break;
            case SYS_EVENT_BOND_ADDED:
                if (current_state == SYS_STATE_PAIRING) {
                    ESP_LOGI(TAG, "New Bond Added. Transitioning: PAIRING -> LOCKED");
                    QA_LOGI(TAG, "[FW-OWN-003] Device transitioned to LOCKED_MODE via bonding");
                    current_state = SYS_STATE_LOCKED;
                }
                break;
            case SYS_EVENT_OTA_START:
                if (current_state != SYS_STATE_HALT) {
                    current_state = SYS_STATE_OTA;
                    ESP_LOGI(TAG, "State Transition: -> OTA");
                }
                break;
            default:
                break;
            }

            // Dispatch to modules
            ota_manager_handle_event(&evt);
            audio_manager_handle_event(&evt);
            motor_controller_handle_event(&evt);

            // Global State Guard: Stop activities if in OTA
            if (current_state == SYS_STATE_OTA) {
                sys_event_t stop_evt = { .id = SYS_EVENT_POWER_OFF };
                audio_manager_handle_event(&stop_evt);
                motor_controller_handle_event(&stop_evt);
            }
            
            audio_manager_handle_event(&evt);
            motor_controller_handle_event(&evt);
        }
    }
    qa_log_stack_watermark("sys_task", "Exit");
}

esp_err_t sys_controller_init(void) {
    sys_queue = xQueueCreate(10, sizeof(sys_event_t));
    CHECK_NULL(sys_queue, TAG, "Queue Create Failed");

    CHECK_ESP(audio_manager_init(), TAG, "Audio Init Failed");
    CHECK_ESP(motor_controller_init(), TAG, "Motor Init Failed");
    
    BaseType_t xRet = xTaskCreate(sys_task, "sys_task", 4096, NULL, 5, &sys_task_handle);
    if (xRet != pdPASS) {
        ESP_LOGE(TAG, "Task Create Failed");
        return ESP_ERR_NO_MEM;
    }
    
    // Ownership State Initialization
    int bonded_devices = esp_ble_get_bond_device_num();
    if (bonded_devices > 0) {
        current_state = SYS_STATE_LOCKED;
        ESP_LOGI(TAG, "State Transition: BOOT -> LOCKED (%d bonded devices)", bonded_devices);
        QA_LOGI(TAG, "[FW-OWN-003] Device in LOCKED_MODE");
    } else {
        current_state = SYS_STATE_PAIRING;
        ESP_LOGI(TAG, "State Transition: BOOT -> PAIRING (%d bonded devices)", bonded_devices);
        QA_LOGI(TAG, "[FW-OWN-002] Device in PAIRING_MODE");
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
    // State transition: ANY -> HALT
    current_state = SYS_STATE_HALT;
    ESP_LOGE(TAG, "State Transition: -> HALT");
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

sys_state_t sys_controller_get_state(void) {
    return current_state;
}
