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
    int16_t buf[256];
    
    while (1) {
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
        size_t read_len = fread(buf, sizeof(int16_t), 256, audio_ctx.file);
        
        if (read_len == 0) {
            ESP_LOGW(TAG, "EOF reached, looping");
            rewind(audio_ctx.file);
            xSemaphoreGive(audio_ctx.mutex);
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        // Process Audio (Gain + Clip)
        for (size_t i = 0; i < read_len; i++) {
            int32_t val = buf[i] * AUDIO_GAIN_DEFAULT;
            if (val > 32767) val = 32767;
            if (val < -32768) val = -32768;
            buf[i] = (int16_t)val;
        }

        // Output to I2S
        size_t written;
        hal_i2s_write(buf, read_len * sizeof(int16_t), &written);

        // Update VU
        process_vu(buf, read_len);

        xSemaphoreGive(audio_ctx.mutex);
        taskYIELD(); // Prevent starving other tasks
    }
}

esp_err_t audio_manager_init(void) {
    audio_ctx.mutex = xSemaphoreCreateMutex();
    audio_ctx.state = AUDIO_STATE_IDLE;
    audio_ctx.file = NULL;
    audio_ctx.vu_level = 0;
    audio_ctx.system_enabled = false;

    CHECK_ESP(hal_i2s_init(), TAG, "I2S Init Failed");
    CHECK_ESP(hal_led_init(), TAG, "LED Init Failed");

    // Open file initially
    audio_ctx.file = fopen(AUDIO_FILE_PATH, "rb");
    if (audio_ctx.file) {
        ESP_LOGI(TAG, "Audio file opened");
    } else {
        ESP_LOGE(TAG, "Audio file not found: %s", AUDIO_FILE_PATH);
    }

    xTaskCreate(audio_task, "audio_task", 4096, NULL, 5, NULL);
    return ESP_OK;
}

void audio_manager_handle_event(sys_event_t *evt) {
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
    audio_ctx.file = fopen(AUDIO_FILE_PATH, "wb");
    
    if (!audio_ctx.file) {
        ESP_LOGE(TAG, "Failed to open file for writing");
        xSemaphoreGive(audio_ctx.mutex);
        return ESP_FAIL;
    }
    
    xSemaphoreGive(audio_ctx.mutex);
    return ESP_OK;
}

void audio_manager_write_chunk(const uint8_t *data, uint32_t len) {
    xSemaphoreTake(audio_ctx.mutex, portMAX_DELAY);
    
    if (audio_ctx.state == AUDIO_STATE_RX_WRITE && audio_ctx.file) {
        fwrite(data, 1, len, audio_ctx.file);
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
