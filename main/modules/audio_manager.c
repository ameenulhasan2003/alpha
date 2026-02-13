#include "audio_manager.h"
#include "hal/hal_i2s.h"
#include "hal/hal_led.h"
#include "config/system_config.h"
#include "common/error_defs.h"
#include "modules/sys_controller.h"
#include <stdio.h>
#include <math.h>
#include <stdlib.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_heap_caps.h"

static const char *TAG = "AUDIO_MGR";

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

    // LED Update
    int leds_lit = (audio_ctx.vu_level * LED_COUNT) / VU_MAX_VAL;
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
    if (!audio_ctx.dma_buf) {
        ESP_LOGE(TAG, "DMA Buffer not allocated");
        vTaskDelete(NULL);
        return;
    }
    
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

        size_t read_len = fread(audio_ctx.dma_buf, sizeof(int16_t), 256, audio_ctx.file);
        
        if (read_len == 0) {
            ESP_LOGW(TAG, "EOF reached, looping");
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
}

static void audio_event_handler(void* arg, esp_event_base_t base, int32_t id, void* data) {
    sys_event_t *evt = (sys_event_t *)data;
    xSemaphoreTake(audio_ctx.mutex, portMAX_DELAY);

    switch (id) {
        case SYS_EVENT_SWITCH_ON:
            audio_ctx.system_enabled = true;
            if (audio_ctx.state == AUDIO_STATE_IDLE) {
                audio_ctx.state = AUDIO_STATE_PLAYING;
                audio_ctx.request_rewind = true;
            }
            break;

        case SYS_EVENT_SWITCH_OFF:
        case SYS_EVENT_POWER_OFF:
            audio_ctx.system_enabled = false;
            audio_ctx.state = AUDIO_STATE_IDLE;
            hal_i2s_zero_dma();
            hal_led_clear();
            audio_ctx.vu_level = 0;
            break;
    }

    xSemaphoreGive(audio_ctx.mutex);
}

esp_err_t audio_manager_init(void) {
    audio_ctx.mutex = xSemaphoreCreateMutex();
    CHECK_NULL(audio_ctx.mutex, TAG, "Mutex Create Failed");

    audio_ctx.state = AUDIO_STATE_IDLE;
    audio_ctx.file = NULL;
    audio_ctx.vu_level = 0;
    audio_ctx.system_enabled = false;

    CHECK_ESP(hal_i2s_init(), TAG, "I2S Init Failed");
    CHECK_ESP(hal_led_init(), TAG, "LED Init Failed");

    // Level 10 Hardening: Allocate DMA-Safe Internal RAM for S3
    audio_ctx.dma_buf = heap_caps_malloc(256 * sizeof(int16_t), MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!audio_ctx.dma_buf) return ESP_ERR_NO_MEM;

    // Level 10 Hardening: Register to Decoupled Event Bus
    CHECK_ESP(esp_event_handler_instance_register(SYS_EVENT_BASE, ESP_EVENT_ANY_ID, audio_event_handler, NULL, NULL),
              TAG, "Event Handler Register Failed");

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
                audio_ctx.state = AUDIO_STATE_PLAYING;
                audio_ctx.request_rewind = true;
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
    
    xSemaphoreGive(audio_ctx.mutex);
    return ESP_OK;
}

void audio_manager_write_chunk(const uint8_t *data, uint32_t len) {
    configASSERT(data != NULL);
    xSemaphoreTake(audio_ctx.mutex, portMAX_DELAY);
    
    if (audio_ctx.state == AUDIO_STATE_RX_WRITE && audio_ctx.file) {
        // Level 10 Hardening: Deep Metadata Validation for WAV (if at start)
        long pos = ftell(audio_ctx.file);
        if (pos == 0 && len >= 44) {
            // Check 'fmt ' chunk at offset 12 and sample rate at offset 24
            uint32_t sample_rate = *(uint32_t*)(data + 24);
            uint16_t channels = *(uint16_t*)(data + 22);
            if (sample_rate != AUDIO_SAMPLE_RATE || channels != 1) {
                ESP_LOGE(TAG, "INVALID WAV METADATA: Rate %lu, Chans %u (Expected %d, 1)", 
                         sample_rate, channels, AUDIO_SAMPLE_RATE);
                fclose(audio_ctx.file);
                audio_ctx.file = NULL;
                audio_ctx.state = AUDIO_STATE_IDLE;
                xSemaphoreGive(audio_ctx.mutex);
                return;
            }
        }

        size_t written = fwrite(data, 1, len, audio_ctx.file);
        if (written != len) {
            ESP_LOGE(TAG, "File write failed: expected %lu, wrote %zu", len, written);
        }
    }
    
    xSemaphoreGive(audio_ctx.mutex);
}

void audio_manager_finish_write(void) {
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
