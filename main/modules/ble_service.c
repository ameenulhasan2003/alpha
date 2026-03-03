/**
 * @file ble_service.c
 * @brief BLE Service - Protocol Handler and Data Router
 * 
 * Architecture:
 * -------------
 * - Queue Ownership: ble_queue (8 packets) owned by ble_service
 * - Task Details: ble_proc, Priority 6, Stack 4096 bytes
 * - Role: BLE packet processing, audio upload coordination, motor command routing
 * 
 * Buffer Management:
 * ------------------
 * - ble_packet_t: Max 512 bytes data payload + 3 bytes header = 515 bytes
 * - Allocated on stack in ble_process_task, copied from GATTS callback
 * - No dynamic allocation
 * 
 * Concurrency:
 * ------------
 * - ble_queue written from ISR context (GATTS callback)
 * - ble_queue read from ble_process_task
 * - No mutex needed (queue is thread-safe)
 * 
 * Protocol Constants:
 * -------------------
 * - PKT_TYPE_AUDIO: 0x01
 * - PKT_TYPE_MOTOR: 0x03
 * - WAV_HEADER_SIZE: 44 bytes
 * - WAV_HEADER_SIG: 'RIFF' (first 2 bytes checked: 'R', 'I')
 */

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
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "common/qa_log.h"

static const char *TAG = "BLE_SVC";

// Protocol Constants
#define PKT_TYPE_AUDIO      0x01
#define PKT_TYPE_MOTOR      0x03
#define WAV_HEADER_SIG_R    'R'
#define WAV_HEADER_SIG_I    'I'
#define WAV_HEADER_SIZE     44

// BLE Protocol State Machine
typedef enum {
    BLE_PROTO_IDLE,       // Waiting for data
    BLE_PROTO_UPLOADING,  // Receiving audio chunks
    BLE_PROTO_COMMAND     // Processing motor command (transient)
} ble_proto_state_t;

// Packet Structure corresponding to Client Protocol
typedef struct {
    uint8_t type;
    uint16_t len;
    uint8_t data[512];
} ble_packet_t;

static QueueHandle_t ble_queue = NULL;
static TaskHandle_t ble_task_handle = NULL;
static esp_ble_adv_params_t adv_params = {
    .adv_int_min = 0x20,
    .adv_int_max = 0x40,
    .adv_type = ADV_TYPE_IND,
    .channel_map = ADV_CHNL_ALL,
    .adv_filter_policy = ADV_FILTER_ALLOW_SCAN_ANY_CON_ANY
};

static void ble_process_task(void *arg) {
    qa_log_stack_watermark("ble_process_task", "Start");
    ble_packet_t pkt;
    uint32_t last_audio_rx_ms = 0;
    ble_proto_state_t proto_state = BLE_PROTO_IDLE;
    
    // Subscribe to Watchdog
    esp_task_wdt_add(NULL);
    
    while (1) {
        esp_task_wdt_reset();
        
        if (xQueueReceive(ble_queue, &pkt, pdMS_TO_TICKS(1000))) {
            
            // Audio Data
            if (pkt.type == PKT_TYPE_AUDIO) {
                last_audio_rx_ms = esp_timer_get_time() / 1000;

                if (pkt.len > WAV_HEADER_SIZE && pkt.data[0] == WAV_HEADER_SIG_R && pkt.data[1] == WAV_HEADER_SIG_I) {
                    // New WAV Header - Start
                    if (proto_state != BLE_PROTO_UPLOADING) {
                        proto_state = BLE_PROTO_UPLOADING;
                        ESP_LOGI(TAG, "Protocol State: IDLE -> UPLOADING");
                    }
                    QA_LOGI("FW-WAV-001", "Valid WAV header accepted");
                    ESP_LOGI(TAG, "Audio Upload START");
                    audio_manager_prepare_write();
                    audio_manager_write_chunk(pkt.data + WAV_HEADER_SIZE, pkt.len - WAV_HEADER_SIZE);
                } else {
                    if (proto_state != BLE_PROTO_UPLOADING) {
                        QA_LOGE("FW-WAV-003", "Invalid WAV header rejected");
                    } else {
                        // Continuation
                        audio_manager_write_chunk(pkt.data, pkt.len);
                    }
                }
            }
            
            // Motor Command
            else if (pkt.type == PKT_TYPE_MOTOR) {
                if (proto_state == BLE_PROTO_UPLOADING) {
                    audio_manager_finish_write();
                    proto_state = BLE_PROTO_IDLE;
                    ESP_LOGI(TAG, "Protocol State: UPLOADING -> IDLE");
                    qa_log_heap_snapshot("End of Upload");
                } else {
                    QA_LOGW("FW-PKT-007", "Finish received mid-upload");
                }
                
                if (pkt.len > 0) {
                    uint8_t speed_code = pkt.data[0];
                    motor_controller_update_speed(speed_code);
                }
            } else {
                QA_LOGW("FW-PKT-004", "Invalid TYPE=0x%02X", pkt.type);
            }
        } else {
            // Check for upload timeout
            if (proto_state == BLE_PROTO_UPLOADING) {
                uint32_t now = esp_timer_get_time() / 1000;
                if (now - last_audio_rx_ms > 5000) { // 5 second timeout
                    ESP_LOGW(TAG, "Audio Upload TIMEOUT - Closing file");
                    audio_manager_finish_write();
                    proto_state = BLE_PROTO_IDLE;
                    ESP_LOGI(TAG, "Protocol State: UPLOADING -> IDLE (timeout)");
                    qa_log_heap_snapshot("End of Upload (Timeout)");
                }
            }
        }
    }
    qa_log_stack_watermark("ble_process_task", "Exit");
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
            if (p->write.len < 4) {
                QA_LOGW("FW-PKT-001", "Packet too small: len=%d", p->write.len);
            }
            if (p->write.len >= 5) {
                ble_packet_t pkt;
                pkt.type = p->write.value[0];
                pkt.len = p->write.len - 4;
                
                if (pkt.len > 512) {
                    QA_LOGE("FW-PKT-003", "Packet too large: len=%d", pkt.len);
                }
                
                if (pkt.len > sizeof(pkt.data)) {
                    QA_LOGW("FW-PKT-002", "Packet fragmented: len=%d -> %d", pkt.len, (int)sizeof(pkt.data));
                    pkt.len = sizeof(pkt.data);
                }
                
                memcpy(pkt.data, p->write.value + 4, pkt.len);
                if (xQueueSend(ble_queue, &pkt, 0) != pdTRUE) {
                    QA_LOGE("FW-QUE-002", "Queue full, packet dropped");
                    ESP_LOGW(TAG, "BLE Queue Full");
                } else {
                    QA_LOGI("FW-QUE-001", "Queue depth=%d", (int)uxQueueMessagesWaiting(ble_queue));
                }
            }
            break;
            
        case ESP_GATTS_CONNECT_EVT:
            ESP_LOGI(TAG, "Client Connected");
            qa_log_heap_snapshot("BLE Connect");
            QA_LOGI("FW-BLE-006", "BLE Client Connected");
            break;
            
        case ESP_GATTS_DISCONNECT_EVT:
            ESP_LOGI(TAG, "Client Disconnected - Triggering Cleanup");
            qa_log_heap_snapshot("BLE Disconnect");
            QA_LOGI("FW-BLE-006", "BLE Client Disconnected");
            // Send empty motor packet to trigger proto_state cleanup in task
            ble_packet_t cleanup_pkt = { .type = PKT_TYPE_MOTOR, .len = 0 };
            xQueueSend(ble_queue, &cleanup_pkt, 0);
            
            esp_ble_gap_start_advertising(&adv_params);
            break;
            
        case ESP_GATTS_MTU_EVT:
            QA_LOGI("FW-BLE-004", "MTU=%d", p->mtu.mtu);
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
    if (ble_queue == NULL) return ESP_ERR_NO_MEM;
    
    BaseType_t xRet = xTaskCreate(ble_process_task, "ble_proc", 4096, NULL, 6, &ble_task_handle);
    if (xRet != pdPASS) return ESP_ERR_NO_MEM;
    
    return ESP_OK;
}
