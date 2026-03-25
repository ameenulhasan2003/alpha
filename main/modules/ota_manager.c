#include "ota_manager.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "common/qa_log.h"
#include "ble_service.h"
#include <inttypes.h>
#include <string.h>
#include <stdlib.h>
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "esp_heap_caps.h"
#include "esp_app_format.h"

static const char *TAG = "OTA_MGR";

/**
 * @brief OTA Progress Tracking structure
 */
typedef struct {
    esp_ota_handle_t ota_handle;
    const esp_partition_t *update_partition;
    size_t bytes_written;
    size_t expected_firmware_size;
    uint32_t current_packet_sequence;
    bool ota_active;
    TimerHandle_t timeout_timer;
} ota_progress_t;

static ota_progress_t ota_ctx = {0};
static ota_state_t current_state = OTA_IDLE;

static void ota_abort_internal(void);

static uint16_t crc16_ccitt(const uint8_t *data, size_t len) {
    uint16_t crc = 0xFFFF;
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int j = 0; j < 8; j++) {
            if (crc & 0x8000) {
                crc = (crc << 1) ^ 0x1021;
            } else {
                crc <<= 1;
            }
        }
    }
    return crc;
}

static void set_state(ota_state_t next_state) {
    ESP_LOGI(TAG, "State Transition: %d -> %d", current_state, next_state);
    current_state = next_state;
}

ota_state_t ota_manager_get_state(void) {
    return current_state;
}

static void ota_timeout_cb(TimerHandle_t xTimer) {
    ESP_LOGW(TAG, "OTA Session Timeout - Inactivity detected");
    ota_abort_internal();
}

static void ota_abort_internal(void) {
    if (ota_ctx.timeout_timer) {
        xTimerStop(ota_ctx.timeout_timer, 0);
    }
    if (ota_ctx.ota_handle != 0) {
        esp_ota_abort(ota_ctx.ota_handle);
    }
    ota_ctx.ota_active = false;
    ota_ctx.ota_handle = 0;
    set_state(OTA_ABORTED);
    QA_LOGW("FW-OTA-003", "OTA Update Aborted");
}

void ota_manager_handle_event(const sys_event_t *evt) {
    switch (evt->id) {
        case SYS_EVENT_OTA_START: {
            if (current_state != OTA_IDLE && current_state != OTA_ABORTED && current_state != OTA_COMPLETE) {
                ESP_LOGW(TAG, "OTA START received in invalid state: %d", current_state);
                return;
            }

            size_t firmware_size = *(size_t *)evt->data;
            ESP_LOGI(TAG, "EVENT_OTA_START: %zu bytes", firmware_size);
            set_state(OTA_STARTING);

            ota_ctx.update_partition = esp_ota_get_next_update_partition(NULL);
            if (ota_ctx.update_partition == NULL) {
                ESP_LOGE(TAG, "No OTA partition found");
                set_state(OTA_ABORTED);
                return;
            }

            if (firmware_size > ota_ctx.update_partition->size) {
                ESP_LOGE(TAG, "Firmware size too large: %zu > %" PRIu32, firmware_size, ota_ctx.update_partition->size);
                set_state(OTA_ABORTED);
                return;
            }

            esp_err_t err = esp_ota_begin(ota_ctx.update_partition, firmware_size, &ota_ctx.ota_handle);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "esp_ota_begin failed: %s", esp_err_to_name(err));
                set_state(OTA_ABORTED);
                return;
            }

            ota_ctx.expected_firmware_size = firmware_size;
            ota_ctx.bytes_written = 0;
            ota_ctx.current_packet_sequence = 0;
            ota_ctx.ota_active = true;

            if (ota_ctx.timeout_timer == NULL) {
                ota_ctx.timeout_timer = xTimerCreate("ota_timeout", pdMS_TO_TICKS(OTA_TIMEOUT_MS), pdFALSE, NULL, ota_timeout_cb);
            }
            if (ota_ctx.timeout_timer) {
                xTimerStart(ota_ctx.timeout_timer, 0);
            }

            set_state(OTA_RECEIVING);
            uint8_t resp = 0x01; // START Success
            ble_service_send_ota_status(&resp, 1);
            QA_LOGI("FW-OTA-001", "OTA Session Initialized. Size: %zu", firmware_size);
            break;
        }

        case SYS_EVENT_OTA_DATA: {
            if (current_state != OTA_RECEIVING) {
                ESP_LOGW(TAG, "OTA DATA received in invalid state: %d", current_state);
                if (evt->data) free(evt->data);
                return;
            }

            // Memory Safety Check
            if (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) < MIN_FREE_HEAP_BYTES) {
                ESP_LOGE(TAG, "Memory critically low: %zu", heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
                uint8_t err_resp[2] = {0xF4, 0x00};
                ble_service_send_ota_status(err_resp, 2);
                ota_abort_internal();
                if (evt->data) free(evt->data);
                return;
            }

            // Reset Timeout Timer
            if (ota_ctx.timeout_timer) {
                xTimerReset(ota_ctx.timeout_timer, 0);
            }

            // Expecting [Seq:2][Len:2][Payload:N][CRC:2]
            if (evt->len < 6) {
                ESP_LOGE(TAG, "OTA DATA packet too short: %u", (unsigned int)evt->len);
                if (evt->data) free(evt->data);
                return;
            }

            const uint8_t *pkt_ptr = (const uint8_t *)evt->data;
            uint16_t seq = (pkt_ptr[0] << 8) | pkt_ptr[1];
            uint16_t payload_len = (pkt_ptr[2] << 8) | pkt_ptr[3];
            uint16_t received_crc = (pkt_ptr[evt->len - 2] << 8) | pkt_ptr[evt->len - 1];

            if (payload_len + 6 != evt->len) {
                ESP_LOGE(TAG, "Packet length mismatch: Expected %u, Got %u", (unsigned int)(payload_len + 6), (unsigned int)evt->len);
                if (evt->data) free(evt->data);
                return;
            }

            // CRC Validation
            uint16_t cal_crc = crc16_ccitt(pkt_ptr, evt->len - 2);
            if (cal_crc != received_crc) {
                ESP_LOGE(TAG, "CRC Mismatch: Expected 0x%04X, Got 0x%04X", received_crc, cal_crc);
                uint8_t err_resp[2] = {0xF1, (uint8_t)seq};
                ble_service_send_ota_status(err_resp, 2);
                if (evt->data) free(evt->data);
                return;
            }

            if (seq != ota_ctx.current_packet_sequence) {
                ESP_LOGE(TAG, "Sequence Mismatch: Expected %" PRIu32 ", Got %u", ota_ctx.current_packet_sequence, seq);
                uint8_t err_resp[2] = {0xF2, (uint8_t)seq};
                ble_service_send_ota_status(err_resp, 2);
                if (evt->data) free(evt->data);
                return;
            }

            const uint8_t *payload = pkt_ptr + 4;
            esp_err_t err = esp_ota_write(ota_ctx.ota_handle, payload, payload_len);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "esp_ota_write failed: %s", esp_err_to_name(err));
                uint8_t err_resp[2] = {0xF3, 0x00};
                ble_service_send_ota_status(err_resp, 2);
                ota_abort_internal();
                if (evt->data) free(evt->data);
                return;
            }

            ota_ctx.bytes_written += payload_len;
            ota_ctx.current_packet_sequence++;

            // ACK with sequence number
            uint8_t ack[3] = { OTA_CMD_DATA, (uint8_t)(seq >> 8), (uint8_t)(seq & 0xFF) };
            ble_service_send_ota_status(ack, 3);

            // Progress Notification
            if (ota_ctx.expected_firmware_size > 0) {
                uint8_t progress = (uint8_t)(ota_ctx.bytes_written * 100 / ota_ctx.expected_firmware_size);
                static uint8_t last_progress_sent = 0;
                if (progress >= last_progress_sent + 5 || progress == 100) {
                    uint8_t prog_pkt[2] = { 0x05, progress };
                    ble_service_send_ota_status(prog_pkt, 2);
                    last_progress_sent = progress;
                }
            }

            if (evt->data) free(evt->data);
            break;
        }

        case SYS_EVENT_OTA_COMPLETE: {
            if (current_state != OTA_RECEIVING) {
                ESP_LOGW(TAG, "OTA COMPLETE received in invalid state: %d", current_state);
                return;
            }

            if (ota_ctx.timeout_timer) {
                xTimerStop(ota_ctx.timeout_timer, 0);
            }

            set_state(OTA_FINALIZING);
            
            if (ota_ctx.bytes_written != ota_ctx.expected_firmware_size) {
                ESP_LOGE(TAG, "Final size mismatch: Written %zu, Expected %zu", ota_ctx.bytes_written, ota_ctx.expected_firmware_size);
                ota_abort_internal();
                return;
            }

            // Metadata Verification
            esp_app_desc_t app_desc;
            esp_err_t err = esp_ota_get_partition_description(ota_ctx.update_partition, &app_desc);
            if (err == ESP_OK) {
                ESP_LOGI(TAG, "New Firmware - Project: %s, Version: %s", app_desc.project_name, app_desc.version);
            }

            err = esp_ota_end(ota_ctx.ota_handle);
            ota_ctx.ota_handle = 0; 
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "esp_ota_end failed: %s", esp_err_to_name(err));
                ota_abort_internal();
                return;
            }

            err = esp_ota_set_boot_partition(ota_ctx.update_partition);
            if (err != ESP_OK) {
                ESP_LOGE(TAG, "esp_ota_set_boot_partition failed: %s", esp_err_to_name(err));
                ota_abort_internal();
                return;
            }

            set_state(OTA_COMPLETE);
            QA_LOGI("FW-OTA-002", "OTA Update Successful. Rebooting...");
            uint8_t final_resp = 0x03; // END Success
            ble_service_send_ota_status(&final_resp, 1);
            
            vTaskDelay(pdMS_TO_TICKS(1000));
            esp_restart();
            break;
        }

        case SYS_EVENT_OTA_ABORT: {
            ota_abort_internal();
            break;
        }

        default:
            break;
    }
}
