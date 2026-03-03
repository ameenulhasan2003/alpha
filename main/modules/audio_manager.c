/**
 * @file audio_manager.c
 * @brief Audio Manager - Playback, VU Meter, and File Management
 * 
 * Architecture:
 * -------------
 * - Task Details: audio_task, Priority 5, Stack 4096 bytes
 * - Role: Audio playback loop, VU meter processing, LED visualization
 * 
 * Mutex Ownership:
 * ----------------
 * - audio_ctx.mutex protects all audio context access
 * - Taken in: event handlers, file operations, playback loop
 * - Never held across blocking operations (except fread)
 * 
 * Buffer Ownership:
 * -----------------
 * - audio_ctx.dma_buf: 256 samples (512 bytes)
 * - Allocated once in audio_manager_init() with malloc()
 * - Never freed (owned for lifetime of application)
 * - Used for I2S DMA transfers
 * 
 * VU Processing:
 * --------------
 * - Attack factor: 6 (fast rise)
 * - Decay factor: 2 (slow fall)
 * - Max value: 32767 (int16_t max)
 * - Scaling: Average amplitude × 5
 * 
 * LED Mapping:
 * ------------
 * - 4 LEDs total
 * - 0-50%: Green LEDs
 * - 50-100%: Red LEDs
 */

#include "audio_manager.h"
#include "hal/hal_i2s.h"
#include "hal/hal_led.h"
#include "config/system_config.h"
#include "common/error_defs.h"
#include "modules/sys_controller.h"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_heap_caps.h"
#include "common/qa_log.h"

static const char *TAG = "AUDIO_MGR";

// Buffer size constant
#define AUDIO_DMA_BUFFER_SAMPLES 256
// Synchronization: Delay LEDs to match I2S DMA Latency 
// Latency = (8 buffers * 1024 bytes) / (2 bytes/sample * 8000 samples/sec) = 0.512s
// Num Chunks to delay = 0.512s / (256 samples / 8000 samples/sec) = 16 chunks
#define VU_SYNC_DELAY_CHUNKS 16

typedef enum {
    AUDIO_STATE_IDLE,
    AUDIO_STATE_PLAYING,
    AUDIO_STATE_RX_WRITE
} audio_state_t;
static struct {
    audio_state_t state;
    FILE *file;
    SemaphoreHandle_t mutex;
    int32_t vu_level;
    bool system_enabled;
    bool request_rewind;
    TaskHandle_t task_handle;
    int16_t *dma_buf;
    // Sync History
    int32_t vu_history[VU_SYNC_DELAY_CHUNKS];
    uint8_t vu_history_idx;
} audio_ctx;

// VU Meter Helpers
static void process_vu(int16_t *samples, size_t count) {
    if (count == 0) return;
    int64_t sum = 0;
    for (size_t i = 0; i < count; i++) {
        sum += abs(samples[i]);
    }
    int32_t avg = (int32_t)(sum / count);
    avg = avg * 5; // Scaling factor from original code

    // Attack/Decay
    if (avg > 32767) avg = 32767;
    
    if (avg > audio_ctx.vu_level)
        audio_ctx.vu_level += (avg - audio_ctx.vu_level) / VU_ATTACK_FACTOR;
    else
        audio_ctx.vu_level -= (audio_ctx.vu_level - avg) / VU_DECAY_FACTOR;
    
    if (audio_ctx.vu_level < 0) audio_ctx.vu_level = 0;
    if (audio_ctx.vu_level > VU_MAX_VAL) audio_ctx.vu_level = VU_MAX_VAL;

    // Synchronization: Apply delay via ring buffer
    audio_ctx.vu_history[audio_ctx.vu_history_idx] = audio_ctx.vu_level;
    audio_ctx.vu_history_idx = (audio_ctx.vu_history_idx + 1) % VU_SYNC_DELAY_CHUNKS;
    
    int32_t delayed_vu = audio_ctx.vu_history[audio_ctx.vu_history_idx];

    // LED Update
    int leds_lit = (delayed_vu * LED_COUNT) / VU_MAX_VAL;
    static int last_leds = -1;
    
    if (leds_lit != last_leds) {
        // Clear first
        for (int i=0; i<LED_COUNT; i++) {
            if (i < leds_lit) {
                if (i < LED_COUNT/2) hal_led_set_pixel(i, 0, 40, 0); // Green
                else hal_led_set_pixel(i, 40, 0, 0); // Red
            } else {
                hal_led_set_pixel(i, 0, 0, 0);
            }
        }
        hal_led_refresh();
        last_leds = leds_lit;
    }
}

static void audio_task(void *arg) {
    qa_log_stack_watermark("audio_task", "Start");
    // Runtime assertion: Buffer must be allocated
    configASSERT(audio_ctx.dma_buf != NULL);
    
    // Subscribe to Watchdog
    esp_task_wdt_add(NULL);
    
    while (1) {
        esp_task_wdt_reset();
        xSemaphoreTake(audio_ctx.mutex, portMAX_DELAY);
        
        // State Machine
        if (audio_ctx.state != AUDIO_STATE_PLAYING || !audio_ctx.system_enabled || !audio_ctx.file) {
            xSemaphoreGive(audio_ctx.mutex);
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        // Logic: Rewind if requested
        if (audio_ctx.request_rewind) {
            ESP_LOGI(TAG, "Audio Rewind");
            rewind(audio_ctx.file);
            audio_ctx.request_rewind = false;
        }

        // Read File
        if (!audio_ctx.file) {
            xSemaphoreGive(audio_ctx.mutex);
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }

        size_t read_len = fread(audio_ctx.dma_buf, sizeof(int16_t), AUDIO_DMA_BUFFER_SAMPLES, audio_ctx.file);
        
        if (read_len == 0) {
            ESP_LOGW(TAG, "EOF reached, looping");
            qa_log_heap_snapshot("After playback completes");
            rewind(audio_ctx.file);
            xSemaphoreGive(audio_ctx.mutex);
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        // Process Audio (Gain + Clip)
        for (size_t i = 0; i < read_len; i++) {
            int32_t val = (int32_t)audio_ctx.dma_buf[i] * AUDIO_GAIN_DEFAULT;
            if (val > 32767) val = 32767;
            if (val < -32768) val = -32768;
            audio_ctx.dma_buf[i] = (int16_t)val;
        }

        // Output to I2S
        size_t written;
        hal_i2s_write(audio_ctx.dma_buf, read_len * sizeof(int16_t), &written);

        // Update VU
        process_vu(audio_ctx.dma_buf, read_len);

        xSemaphoreGive(audio_ctx.mutex);
        taskYIELD(); // Prevent starving other tasks
    }
    qa_log_stack_watermark("audio_task", "Exit");
}

esp_err_t audio_manager_init(void) {
    audio_ctx.mutex = xSemaphoreCreateMutex();
    CHECK_NULL(audio_ctx.mutex, TAG, "Mutex Create Failed");

    audio_ctx.state = AUDIO_STATE_IDLE;
    audio_ctx.file = NULL;
    audio_ctx.vu_level = 0;
    audio_ctx.system_enabled = false;
    audio_ctx.vu_history_idx = 0;
    memset(audio_ctx.vu_history, 0, sizeof(audio_ctx.vu_history));

    CHECK_ESP(hal_i2s_init(), TAG, "I2S Init Failed");
    CHECK_ESP(hal_led_init(), TAG, "LED Init Failed");

    // Allocate DMA buffer (compile-time size limit)
    audio_ctx.dma_buf = malloc(AUDIO_DMA_BUFFER_SAMPLES * sizeof(int16_t));
    if (!audio_ctx.dma_buf) return ESP_ERR_NO_MEM;

    // Open file initially with retries
    int file_retries = 3;
    while (file_retries-- > 0) {
        audio_ctx.file = fopen(AUDIO_FILE_PATH, "rb");
        if (audio_ctx.file) {
            ESP_LOGI(TAG, "Audio file opened");
            break;
        }
        ESP_LOGW(TAG, "Audio file open failed (retrying %d...): %s", file_retries, AUDIO_FILE_PATH);
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    
    if (!audio_ctx.file) {
        ESP_LOGE(TAG, "Audio file not found or inaccessible: %s", AUDIO_FILE_PATH);
    }

    BaseType_t xRet = xTaskCreate(audio_task, "audio_task", 4096, NULL, 5, &audio_ctx.task_handle);
    if (xRet != pdPASS) {
        ESP_LOGE(TAG, "Task Create Failed");
        return ESP_FAIL;
    }

    return ESP_OK;
}

void audio_manager_handle_event(sys_event_t *evt) {
    configASSERT(evt != NULL);
    xSemaphoreTake(audio_ctx.mutex, portMAX_DELAY);

    switch (evt->id) {
        case SYS_EVENT_SWITCH_ON:
            audio_ctx.system_enabled = true;
            if (audio_ctx.state == AUDIO_STATE_IDLE) {
                if (!audio_ctx.file) {
                    QA_LOGW("FW-PLAY-003", "Playback requested but no file present");
                }
                audio_ctx.state = AUDIO_STATE_PLAYING;
                audio_ctx.request_rewind = true;
                QA_LOGI("FW-PLAY-001", "Playback started");
            }
            break;

        case SYS_EVENT_SWITCH_OFF:
            audio_ctx.system_enabled = false;
            audio_ctx.state = AUDIO_STATE_IDLE;
            hal_i2s_zero_dma();
            hal_led_clear();
            audio_ctx.vu_level = 0;
            break;
        
        default:
            break;
    }

    xSemaphoreGive(audio_ctx.mutex);
}

esp_err_t audio_manager_prepare_write(void) {
    xSemaphoreTake(audio_ctx.mutex, portMAX_DELAY);
    
    if (audio_ctx.file) {
        fclose(audio_ctx.file);
        audio_ctx.file = NULL;
    }
    
    audio_ctx.state = AUDIO_STATE_RX_WRITE;
    
    int write_retries = 3;
    while (write_retries-- > 0) {
        audio_ctx.file = fopen(AUDIO_FILE_PATH, "wb");
        if (audio_ctx.file) break;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    
    if (!audio_ctx.file) {
        ESP_LOGE(TAG, "Failed to open file for writing: %s", AUDIO_FILE_PATH);
        xSemaphoreGive(audio_ctx.mutex);
        return ESP_ERR_NOT_FOUND;
    }
    
    QA_LOGI(TAG, "[FW-FS-001] File write operation started");
    xSemaphoreGive(audio_ctx.mutex);
    return ESP_OK;
}

void audio_manager_write_chunk(const uint8_t *data, uint32_t len) {
    configASSERT(data != NULL);
    xSemaphoreTake(audio_ctx.mutex, portMAX_DELAY);
    
    if (audio_ctx.state == AUDIO_STATE_RX_WRITE && audio_ctx.file) {
        size_t written = fwrite(data, 1, len, audio_ctx.file);
        if (written != len) {
            ESP_LOGE(TAG, "File write failed: expected %lu, wrote %zu", len, written);
        }
    }
    
    xSemaphoreGive(audio_ctx.mutex);
}

void audio_manager_finish_write(void) {
    qa_log_heap_snapshot("End of audio upload");
    QA_LOGI(TAG, "[FW-FS-001] File write operation completed");
    xSemaphoreTake(audio_ctx.mutex, portMAX_DELAY);
    
    if (audio_ctx.file) {
        fclose(audio_ctx.file);
        audio_ctx.file = NULL;
    }

    // Reopen for reading
    audio_ctx.file = fopen(AUDIO_FILE_PATH, "rb");
    if (audio_ctx.file) {
        ESP_LOGI(TAG, "Audio file reopened for playback");
    }
    
    // Restore state
    audio_ctx.state = audio_ctx.system_enabled ? AUDIO_STATE_PLAYING : AUDIO_STATE_IDLE;
    
    xSemaphoreGive(audio_ctx.mutex);
}
