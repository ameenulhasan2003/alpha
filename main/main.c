/* =========================================================================
   Firmware Refactoring - Modular Architecture
   =========================================================================
   
   Architecture Overview:
   ----------------------
   - APP:      main.c (Initialization only)
   - MODULES:  System, Audio, Motor, Switch, BLE (State Machines)
   - HAL:      GPIO, I2S, LEDC, LED Strip (Hardware Abstraction)
   - DRIVERS:  ESP-IDF Drivers (Hidden behind HAL)

   Concurrency:
   ------------
   - Audio File: Protected by Mutex (Audio Manager)
   - BLE Queue:  Queue handling in BLE Service
   - System Queue: Event dispatching in System Controller

   ========================================================================= */

#include "nvs_flash.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_system.h"
#include "common/qa_log.h"

// Modules
#include "modules/sys_controller.h"
#include "modules/switch_driver.h"
#include "modules/ble_service.h"

// Config
#include "config/system_config.h"
#include "common/error_defs.h"

static const char *TAG = "APP_MAIN";

/**
 * @brief Initialize LittleFS
 */
static void init_filesystem(void)
{
    esp_vfs_littlefs_conf_t fs = {
        .base_path = FS_BASE_PATH,
        .partition_label = "littlefs",
        .format_if_mount_failed = true
    };
    
    esp_err_t ret = esp_vfs_littlefs_register(&fs);
    if (ret != ESP_OK) {
        if (ret == ESP_FAIL) {
            ESP_LOGE(TAG, "Failed to mount or format filesystem");
        } else if (ret == ESP_ERR_NOT_FOUND) {
            ESP_LOGE(TAG, "Failed to find LittleFS partition");
        } else {
            ESP_LOGE(TAG, "Failed to initialize LittleFS (%s)", esp_err_to_name(ret));
        }
        return;
    }
    ESP_LOGI(TAG, "LittleFS mounted at %s", FS_BASE_PATH);
    QA_LOGI(TAG, "[FW-FS-002] LittleFS mounted successfully");
}

void app_main(void)
{
    ESP_LOGI(TAG, "Booting...");
    esp_reset_reason_t reason = esp_reset_reason();
    QA_LOGI(TAG, "[BOOT] Reset Reason: %d", reason);

    // 1. Initialize NVS (Required for WiFi/BT and Persistence)
    esp_err_t ret = ESP_OK;
    int nvs_retries = 3;
    while (nvs_retries-- > 0) {
        ret = nvs_flash_init();
        if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
            ESP_LOGW(TAG, "NVS Erase/Init Required...");
            if (nvs_flash_erase() != ESP_OK) continue;
            ret = nvs_flash_init();
        }
        if (ret == ESP_OK) break;
        vTaskDelay(pdMS_TO_TICKS(100)); // Wait before retry
    }
    
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "FATAL: NVS Init Failed after retries (%s)", esp_err_to_name(ret));
        sys_controller_halt(ret);
    }
    ESP_LOGI(TAG, "NVS Initialized");

    // 2. Initialize Filesystem
    init_filesystem();

    // 3. Initialize System Controller (and downstream modules: Audio, Motor)
    ret = sys_controller_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "FATAL: System Controller Init Failed (%s)", esp_err_to_name(ret));
        sys_controller_halt(ret);
    }

    // 4. Initialize Inputs (Switch)
    ret = switch_driver_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "FATAL: Switch Driver Init Failed (%s)", esp_err_to_name(ret));
        sys_controller_halt(ret);
    }

    // 5. Initialize BLE
    ret = ble_service_init();
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "FATAL: BLE Service Init Failed (%s)", esp_err_to_name(ret));
        sys_controller_halt(ret);
    }

    ESP_LOGI(TAG, "System READY");
}