/**
 * @file ble_service.c
 * @brief BLE Service - Protocol Handler and Data Router with Security & Bonding
 * 
 * Architecture:
 * -------------
 * - Queue Ownership: ble_queue (8 packets) owned by ble_service
 * - Task Details: ble_proc, Priority 6, Stack 4096 bytes
 * - Role: BLE packet processing, audio upload coordination, motor command routing
 * - Security: Implements secure pairing & bonding ownership model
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
 * - PKT_TYPE_RESET_OWNER: 0x05
 * - WAV_HEADER_SIZE: 44 bytes
 * - WAV_HEADER_SIG: 'RIFF' (first 2 bytes checked: 'R', 'I')
 */

#include "ble_service.h"
#include "config/system_config.h"
#include "common/error_defs.h"
#include "modules/audio_manager.h"
#include "modules/motor_controller.h"
#include "modules/sys_controller.h"
#include "modules/ota_manager.h"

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
#define PKT_TYPE_RESET_OWNER 0x05
#define WAV_HEADER_SIG_R    'R'
#define WAV_HEADER_SIG_I    'I'
#define WAV_HEADER_SIZE     44

// OTA Constants
#define OTA_HANDLE_COUNT    8

// BLE Protocol State Machine
typedef enum {
    BLE_PROTO_IDLE,       // Waiting for data
    BLE_PROTO_UPLOADING,  // Receiving audio chunks
    BLE_PROTO_COMMAND,    // Processing motor command (transient)
    BLE_PROTO_OTA         // Performing OTA Update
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

static uint16_t current_conn_id = 0xFFFF;
static esp_bd_addr_t current_remote_bda;
static uint16_t ble_svc_handle = 0;
static uint16_t ble_char_val_handle = 0;
static uint16_t ota_svc_handle = 0;
static uint16_t ota_ctrl_char_val_handle = 0;
static uint16_t ota_data_char_val_handle = 0;
static esp_gatt_if_t gatts_if_global = 0;
static bool ble_link_secured = false;

void ble_service_send_ota_status(const uint8_t *data, size_t len) {
    if (current_conn_id != 0xFFFF && ota_ctrl_char_val_handle != 0) {
        esp_ble_gatts_send_indicate(gatts_if_global, current_conn_id, ota_ctrl_char_val_handle, len, (uint8_t *)data, false);
    }
}

static bool is_device_bonded(esp_bd_addr_t bda) {
    int dev_num = esp_ble_get_bond_device_num();
    if (dev_num == 0) return false;
    
    esp_ble_bond_dev_t *dev_list = (esp_ble_bond_dev_t *)malloc(sizeof(esp_ble_bond_dev_t) * dev_num);
    bool bonded = false;
    if (dev_list) {
        if (esp_ble_get_bond_device_list(&dev_num, dev_list) == ESP_OK) {
            for (int i = 0; i < dev_num; i++) {
                if (memcmp(bda, dev_list[i].bd_addr, ESP_BD_ADDR_LEN) == 0) {
                    bonded = true;
                    break;
                }
            }
        }
        free(dev_list);
    }
    return bonded;
}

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
                } else if (pkt.len > 0) {
                    QA_LOGW("FW-PKT-007", "Finish received mid-upload");
                }
                
                if (pkt.len > 0) {
                    uint8_t speed_code = pkt.data[0];
                    motor_controller_update_speed(speed_code);
                }
            } 
            
            // Reset Owner Command
            else if (pkt.type == PKT_TYPE_RESET_OWNER) {
                ESP_LOGW(TAG, "App-based Reset Owner Received");
                sys_event_t reset_evt = { .id = SYS_EVENT_RESET_OWNER };
                sys_controller_send_event(&reset_evt);
            }
            
            else {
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

static esp_ble_adv_data_t adv_data = {
    .include_name = true,
};

static void gatts_cb(esp_gatts_cb_event_t e, esp_gatt_if_t i, esp_ble_gatts_cb_param_t *p) {
    switch (e) {
        case ESP_GATTS_REG_EVT:
            gatts_if_global = i;
            esp_ble_gap_set_device_name(DEVICE_NAME);
            esp_ble_gap_config_adv_data(&adv_data);
            esp_ble_gatts_create_service(i, &(esp_gatt_srvc_id_t){
                .is_primary = true, .id.uuid.len = ESP_UUID_LEN_16, .id.uuid.uuid.uuid16 = BLE_SERVICE_UUID
            }, BLE_HANDLE_COUNT);
            esp_ble_gatts_create_service(i, &(esp_gatt_srvc_id_t){
                .is_primary = true, .id.uuid.len = ESP_UUID_LEN_16, .id.uuid.uuid.uuid16 = OTA_SERVICE_UUID
            }, OTA_HANDLE_COUNT);
            break;
            
        case ESP_GATTS_CREATE_EVT:
            if (p->create.service_id.id.uuid.uuid.uuid16 == BLE_SERVICE_UUID) {
                ble_svc_handle = p->create.service_handle;
                esp_ble_gatts_add_char(ble_svc_handle, &(esp_bt_uuid_t){
                    .len = ESP_UUID_LEN_16, .uuid.uuid16 = BLE_CHAR_UUID
                }, ESP_GATT_PERM_WRITE_ENCRYPTED, 
                ESP_GATT_CHAR_PROP_BIT_WRITE | ESP_GATT_CHAR_PROP_BIT_WRITE_NR, 
                NULL, NULL);
                esp_ble_gatts_start_service(ble_svc_handle);
            } else if (p->create.service_id.id.uuid.uuid.uuid16 == OTA_SERVICE_UUID) {
                ota_svc_handle = p->create.service_handle;
                // OTA Control Char: WRITE, NOTIFY
                esp_ble_gatts_add_char(ota_svc_handle, &(esp_bt_uuid_t){
                    .len = ESP_UUID_LEN_16, .uuid.uuid16 = OTA_CONTROL_CHAR_UUID
                }, ESP_GATT_PERM_WRITE, 
                ESP_GATT_CHAR_PROP_BIT_WRITE | ESP_GATT_CHAR_PROP_BIT_NOTIFY, 
                NULL, NULL);
            }
            break;
            
        case ESP_GATTS_ADD_CHAR_EVT: {
            uint16_t char_uuid = 0;
            if (p->add_char.char_uuid.len == ESP_UUID_LEN_16) {
                char_uuid = p->add_char.char_uuid.uuid.uuid16;
            }
            if (char_uuid == BLE_CHAR_UUID) {
                ble_char_val_handle = p->add_char.attr_handle;
            } else if (char_uuid == OTA_CONTROL_CHAR_UUID) {
                ota_ctrl_char_val_handle = p->add_char.attr_handle;
                
                // Add the CCCD descriptor only after the specific characteristic is added
                esp_ble_gatts_add_char_descr(ota_svc_handle, &(esp_bt_uuid_t){
                    .len = ESP_UUID_LEN_16, .uuid.uuid16 = ESP_GATT_UUID_CHAR_CLIENT_CONFIG
                }, ESP_GATT_PERM_READ | ESP_GATT_PERM_WRITE, NULL, NULL);

            } else if (char_uuid == OTA_DATA_CHAR_UUID) {
                ota_data_char_val_handle = p->add_char.attr_handle;
                // Start the service only after all characteristics and descriptors are completely added
                esp_ble_gatts_start_service(ota_svc_handle);
            }
            break;
        }

        case ESP_GATTS_ADD_CHAR_DESCR_EVT: {
            if (p->add_char_descr.service_handle == ota_svc_handle && 
                p->add_char_descr.descr_uuid.len == ESP_UUID_LEN_16 && 
                p->add_char_descr.descr_uuid.uuid.uuid16 == ESP_GATT_UUID_CHAR_CLIENT_CONFIG) {
                
                // OTA Data Char: WRITE
                esp_ble_gatts_add_char(ota_svc_handle, &(esp_bt_uuid_t){
                    .len = ESP_UUID_LEN_16, .uuid.uuid16 = OTA_DATA_CHAR_UUID
                }, ESP_GATT_PERM_WRITE, 
                ESP_GATT_CHAR_PROP_BIT_WRITE | ESP_GATT_CHAR_PROP_BIT_WRITE_NR, 
                NULL, NULL);
            }
            break;
        }

        case ESP_GATTS_WRITE_EVT: {
            ble_packet_t pkt;
            memset(&pkt, 0, sizeof(pkt));

            // Determine which characteristic was written based on handle
            if (p->write.handle == ble_char_val_handle) { // Main BLE Char
                if (p->write.len >= 5) {
                    pkt.type = p->write.value[0];
                    pkt.len = p->write.len - 4;
                    if (pkt.len > 512) pkt.len = 512;
                    memcpy(pkt.data, p->write.value + 4, pkt.len);
                    
                    // Security check for reset command
                    if (pkt.type == PKT_TYPE_RESET_OWNER) {
                        if (!is_device_bonded(current_remote_bda)) {
                            QA_LOGE("FW-SEC-001", "Reset rejected: Not bonded");
                            break;
                        }
                    }

                    if (xQueueSend(ble_queue, &pkt, 0) != pdTRUE) {
                        ESP_LOGW(TAG, "BLE Queue Full");
                    }
                }
            } else if (p->write.handle == ota_ctrl_char_val_handle) { // OTA_CONTROL_CHAR
                if (!ble_link_secured) {
                    ESP_LOGW(TAG, "OTA rejected: link not encrypted yet");
                    return;
                }
                uint8_t cmd = p->write.value[0];
                sys_event_t ota_evt = {0};
                if (cmd == OTA_CMD_START && p->write.len >= 5) {
                    size_t *size = malloc(sizeof(size_t));
                    if (size) {
                        memcpy(size, p->write.value + 1, sizeof(size_t));
                        ota_evt.id = SYS_EVENT_OTA_START;
                        ota_evt.data = size;
                        ota_evt.len = sizeof(size_t);
                        sys_controller_send_event(&ota_evt);
                    }
                } else if (cmd == OTA_CMD_END) {
                    ota_evt.id = SYS_EVENT_OTA_COMPLETE;
                    sys_controller_send_event(&ota_evt);
                } else if (cmd == OTA_CMD_ABORT) {
                    ota_evt.id = SYS_EVENT_OTA_ABORT;
                    sys_controller_send_event(&ota_evt);
                }
            } else if (p->write.handle == ota_data_char_val_handle) { // OTA_DATA_CHAR
                uint8_t *data = malloc(p->write.len);
                if (data) {
                    memcpy(data, p->write.value, p->write.len);
                    sys_event_t ota_evt = {
                        .id = SYS_EVENT_OTA_DATA,
                        .data = data,
                        .len = p->write.len
                    };
                    sys_controller_send_event(&ota_evt);
                }
            }
            break;
        }
            
        case ESP_GATTS_CONNECT_EVT:
            if (current_conn_id != 0xFFFF) {
                ESP_LOGW(TAG, "Connection rejected: Another client already connected (ID: %d)", current_conn_id);
                esp_ble_gatts_close(i, p->connect.conn_id);
                return;
            }

            ESP_LOGI(TAG, "Client Connected (ID: %d) BDA: %02x:%02x:%02x:%02x:%02x:%02x", 
                     p->connect.conn_id, p->connect.remote_bda[0], p->connect.remote_bda[1], 
                     p->connect.remote_bda[2], p->connect.remote_bda[3], p->connect.remote_bda[4], 
                     p->connect.remote_bda[5]);
            
            current_conn_id = p->connect.conn_id;
            memcpy(current_remote_bda, p->connect.remote_bda, ESP_BD_ADDR_LEN);

            bool bonded = is_device_bonded(p->connect.remote_bda);
            sys_state_t state = sys_controller_get_state();
            
            ESP_LOGI(TAG, "Security Check - Mode: %s, Device Bonded: %s", 
                     (state == SYS_STATE_LOCKED) ? "LOCKED" : "PAIRING",
                     bonded ? "YES" : "NO");

            // Hardened Lock Trigger: If we see ANY bond while in PAIRING, force the lock
            if (state == SYS_STATE_PAIRING && esp_ble_get_bond_device_num() > 0) {
                ESP_LOGW(TAG, "Bond exists but system in PAIRING. Forcing Lock...");
                sys_event_t bond_evt = { .id = SYS_EVENT_BOND_ADDED };
                sys_controller_send_event(&bond_evt);
                state = SYS_STATE_LOCKED; // Update local copy for immediate check
            }
            
            if (state == SYS_STATE_LOCKED) {
                if (!bonded) {
                    ESP_LOGW(TAG, "Unauthorized connection rejected in LOCKED state.");
                    QA_LOGW(TAG, "[FW-SEC-002] Unauthorized connection rejected");
                    esp_ble_gatts_close(i, p->connect.conn_id);
                    return;
                }
            }

            // Always trigger encryption for unbonded devices to initiate pairing/bonding
            if (!bonded) {
                ESP_LOGI(TAG, "Unbonded device. Initiating pairing/encryption...");
                esp_ble_set_encryption(p->connect.remote_bda, ESP_BLE_SEC_ENCRYPT);
            } else {
                ESP_LOGI(TAG, "Bonded owner reconnecting. Securing link...");
                esp_ble_set_encryption(p->connect.remote_bda, ESP_BLE_SEC_ENCRYPT);
            }

            qa_log_heap_snapshot("BLE Connect");
            QA_LOGI("FW-BLE-006", "BLE Client Connected");
            break;
            
        case ESP_GATTS_DISCONNECT_EVT:
            ESP_LOGI(TAG, "Client Disconnected - Triggering Cleanup");
            current_conn_id = 0xFFFF;
            ble_link_secured = false;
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

static void gap_cb(esp_gap_ble_cb_event_t e, esp_ble_gap_cb_param_t *p) {
    switch (e) {
        case ESP_GAP_BLE_ADV_DATA_SET_COMPLETE_EVT:
            esp_ble_gap_start_advertising(&adv_params);
            break;
        
        case ESP_GAP_BLE_AUTH_CMPL_EVT:
            if (p->ble_security.auth_cmpl.success) {
                ble_link_secured = true;
                ESP_LOGI(TAG, "Authentication Successful. Bonded: %d", p->ble_security.auth_cmpl.auth_mode);
                QA_LOGI(TAG, "[FW-SEC-003] Authentication Success");
                
                // Trigger real-time lock transition
                sys_event_t bond_evt = { .id = SYS_EVENT_BOND_ADDED };
                sys_controller_send_event(&bond_evt);
            } else {
                ESP_LOGE(TAG, "Authentication Failed: %d", p->ble_security.auth_cmpl.fail_reason);
                QA_LOGE(TAG, "[FW-SEC-004] Authentication Failure");
            }
            break;

        case ESP_GAP_BLE_SEC_REQ_EVT:
            ESP_LOGI(TAG, "Security Request from peer. Accepting...");
            esp_ble_gap_security_rsp(p->ble_security.ble_req.bd_addr, true);
            break;

        default: break;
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
    
    // Configure Security Parameters
    esp_ble_auth_req_t auth_req = ESP_LE_AUTH_REQ_SC_BOND; // Secure Connection + Bonding
    esp_ble_io_cap_t iocap = ESP_IO_CAP_NONE;             // No keyboard/display
    uint8_t key_size = 16;
    uint8_t init_key = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK;
    uint8_t rsp_key = ESP_BLE_ENC_KEY_MASK | ESP_BLE_ID_KEY_MASK;

    esp_ble_gap_set_security_param(ESP_BLE_SM_AUTHEN_REQ_MODE, &auth_req, sizeof(uint8_t));
    esp_ble_gap_set_security_param(ESP_BLE_SM_IOCAP_MODE, &iocap, sizeof(uint8_t));
    esp_ble_gap_set_security_param(ESP_BLE_SM_MAX_KEY_SIZE, &key_size, sizeof(uint8_t));
    esp_ble_gap_set_security_param(ESP_BLE_SM_SET_INIT_KEY, &init_key, sizeof(uint8_t));
    esp_ble_gap_set_security_param(ESP_BLE_SM_SET_RSP_KEY, &rsp_key, sizeof(uint8_t));

    // Setup Advertising Data
    adv_data.flag = ESP_BLE_ADV_FLAG_GEN_DISC | ESP_BLE_ADV_FLAG_BREDR_NOT_SPT;
    
    // Create Task and Queue
    ble_queue = xQueueCreate(8, sizeof(ble_packet_t));
    if (ble_queue == NULL) return ESP_ERR_NO_MEM;
    
    BaseType_t xRet = xTaskCreate(ble_process_task, "ble_proc", 4096, NULL, 6, &ble_task_handle);
    if (xRet != pdPASS) return ESP_ERR_NO_MEM;
    
    return ESP_OK;
}
