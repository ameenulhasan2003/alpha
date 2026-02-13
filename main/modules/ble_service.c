#include "ble_service.h"
#include "config/system_config.h"
#include "common/error_defs.h"
#include "modules/audio_manager.h"
#include "modules/motor_controller.h"

#include "esp_bt.h"
#include "esp_gap_ble_api.h"
#include "esp_gatts_api.h"
#include "esp_bt_main.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include <string.h>

static const char *TAG = "BLE_SVC";

// Packet Structure corresponding to Client Protocol
typedef struct {
    uint8_t type;
    uint16_t len;
    uint8_t data[512];
} ble_packet_t;

static QueueHandle_t ble_queue = NULL;
static esp_ble_adv_params_t adv_params = {
    .adv_int_min = 0x20,
    .adv_int_max = 0x40,
    .adv_type = ADV_TYPE_IND,
    .channel_map = ADV_CHNL_ALL,
    .adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY
};

static void ble_process_task(void *arg) {
    ble_packet_t pkt;
    while (1) {
        if (xQueueReceive(ble_queue, &pkt, portMAX_DELAY)) {
            
            // 0x01: Audio Data
            if (pkt.type == 0x01) {
                if (pkt.len > 44 && pkt.data[0] == 'R' && pkt.data[1] == 'I') {
                    // New WAV Header - Start
                    ESP_LOGI(TAG, "Audio Upload START");
                    audio_manager_prepare_write();
                    audio_manager_write_chunk(pkt.data + 44, pkt.len - 44);
                } else {
                    // Continuation
                    audio_manager_write_chunk(pkt.data, pkt.len);
                }
            }
            
            // 0x03: Motor Command
            else if (pkt.type == 0x03) {
                // Finish audio write if we were writing
                audio_manager_finish_write(); 
                
                if (pkt.len > 0) {
                    uint8_t speed_code = pkt.data[0];
                    motor_controller_update_speed(speed_code);
                }
            }
        }
    }
}

static void gatts_cb(esp_gatts_cb_event_t e, esp_gatt_if_t i, esp_ble_gatts_cb_param_t *p) {
    switch (e) {
        case ESP_GATTS_REG_EVT:
            esp_ble_gatts_create_service(i, &(esp_gatt_srvc_id_t){
                .is_primary = true, .id.uuid.len = ESP_UUID_LEN_16, .id.uuid.uuid.uuid16 = BLE_SERVICE_UUID
            }, BLE_HANDLE_COUNT);
            break;
            
        case ESP_GATTS_CREATE_EVT:
            esp_ble_gatts_add_char(p->create.service_handle, &(esp_bt_uuid_t){
                .len = ESP_UUID_LEN_16, .uuid.uuid16 = BLE_CHAR_UUID
            }, ESP_GATT_PERM_WRITE, 
               ESP_GATT_CHAR_PROP_BIT_WRITE | ESP_GATT_CHAR_PROP_BIT_WRITE_NR, 
               NULL, NULL);
            esp_ble_gatts_start_service(p->create.service_handle);
            break;
            
        case ESP_GATTS_WRITE_EVT:
            if (p->write.len >= 5) {
                ble_packet_t pkt;
                pkt.type = p->write.value[0];
                pkt.len = p->write.len - 4;
                if (pkt.len > sizeof(pkt.data)) pkt.len = sizeof(pkt.data);
                
                memcpy(pkt.data, p->write.value + 4, pkt.len);
                if (xQueueSend(ble_queue, &pkt, 0) != pdTRUE) {
                    ESP_LOGW(TAG, "BLE Queue Full");
                }
            }
            break;
            
        case ESP_GATTS_CONNECT_EVT:
            ESP_LOGI(TAG, "Client Connected");
            break;
            
        case ESP_GATTS_DISCONNECT_EVT:
            ESP_LOGI(TAG, "Client Disconnected");
            esp_ble_gap_start_advertising(&adv_params);
            break;
        
        default: break;
    }
}

static esp_ble_adv_data_t adv_data = {
    .include_name = true,
};

static void gap_cb(esp_gap_ble_cb_event_t e, esp_ble_gap_cb_param_t *p) {
    if (e == ESP_GAP_BLE_ADV_DATA_SET_COMPLETE_EVT) {
        esp_ble_gap_start_advertising(&adv_params);
    }
}

esp_err_t ble_service_init(void) {
    esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);
    
    esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    CHECK_ESP(esp_bt_controller_init(&bt_cfg), TAG, "BT Controller Init Failed");
    CHECK_ESP(esp_bt_controller_enable(ESP_BT_MODE_BLE), TAG, "BT Enable Failed");
    CHECK_ESP(esp_bluedroid_init(), TAG, "Bluedroid Init Failed");
    CHECK_ESP(esp_bluedroid_enable(), TAG, "Bluedroid Enable Failed");
    
    CHECK_ESP(esp_ble_gap_register_callback(gap_cb), TAG, "GAP Callback Register Failed");
    CHECK_ESP(esp_ble_gatts_register_callback(gatts_cb), TAG, "GATTS Callback Register Failed");
    CHECK_ESP(esp_ble_gatts_app_register(0), TAG, "App Register Failed");
    
    // Setup Advertising Data
    adv_data.flag = ESP_BLE_ADV_FLAG_GEN_DISC | ESP_BLE_ADV_FLAG_BREDR_NOT_SPT;
    CHECK_ESP(esp_ble_gap_set_device_name(DEVICE_NAME), TAG, "Set Name Failed");
    CHECK_ESP(esp_ble_gap_config_adv_data(&adv_data), TAG, "Adv Data Failed");
    
    // Create Task and Queue
    ble_queue = xQueueCreate(8, sizeof(ble_packet_t));
    CHECK_NULL(ble_queue, TAG, "BLE Queue Create Failed");
    
    xTaskCreate(ble_process_task, "ble_proc", 4096, NULL, 6, NULL);
    
    return ESP_OK;
}
