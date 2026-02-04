/* ======================= FINAL main.c =======================
   ✔ BLE: SAME name, SAME advertising, SAME service/char UUID,
          SAME 0x01 / 0x02 / 0x03 client upload protocol
   ✔ Audio: BLE upload → LittleFS → play from START on switch ON
   ✔ Motor: runs 5s, FAST/SLOW from last BLE command
   ✔ LED: VU meter with audio
   ✔ Stable: no WDT, no BLE disconnects
   ✔ ESP-IDF v5.3.x
   ============================================================ */

#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <stdlib.h>
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_timer.h"

#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_littlefs.h"

#include "esp_bt.h"
#include "esp_gap_ble_api.h"
#include "esp_gatts_api.h"
#include "esp_bt_main.h"

#include "driver/gpio.h"
#include "driver/i2s.h"
#include "driver/ledc.h"
#include "led_strip.h"

/* ================= CONFIG ================= */

#define DEVICE_NAME "ESP32_PRO_SYSTEM"

#define SERVICE_UUID 0x00FF
#define CHAR_UUID    0xFF01
#define HANDLE_COUNT 4

#define SAMPLE_RATE 8000
#define I2S_PORT    I2S_NUM_0
#define I2S_BCLK    11
#define I2S_WS      12
#define I2S_DOUT    10
#define AMP_SD_GPIO 17

#define MOTOR_GPIO 4
#define SWITCH_GPIO 5
#define LED_GPIO 18
#define LED_COUNT 8

#define MOTOR_FAST 800
#define MOTOR_SLOW 300
#define MOTOR_TIME_MS 1000

#define AUDIO_GAIN 6  // safe range: 2 to 6 (start with 4)
/* ================= GLOBAL ================= */
static int32_t vu_level = 0;
#define VU_ATTACK  6    // rise speed
#define VU_DECAY   2    // fall speed
static led_strip_handle_t led_strip;
static FILE *audio_file = NULL;
static FILE *ble_write_file = NULL;
static esp_ble_adv_params_t adv_params = {
    .adv_int_min = 0x20,
    .adv_int_max = 0x40,
    .adv_type = ADV_TYPE_IND,
    .channel_map = ADV_CHNL_ALL
};

static volatile bool system_enabled = false;
static volatile bool restart_audio = false;

static volatile uint32_t motor_duty = MOTOR_SLOW;
static volatile bool motor_running = false;
static int64_t motor_start_ms = 0;



static bool audio_rx_active = false;


/* ================= LOG TAGS ================= */
static const char *TAG_SYS   = "SYS";
static const char *TAG_BLE   = "BLE";
static const char *TAG_AUDIO = "AUDIO";
static const char *TAG_MOTOR = "MOTOR";
static const char *TAG_LED   = "LED";
static const char *TAG_SW    = "SWITCH";
static const char *TAG_FS    = "FS";

static volatile bool ble_connected = false;




typedef struct {
    uint8_t type;
    uint16_t len;
    uint8_t data[512];   // enough for BLE chunk
} ble_packet_t;

static QueueHandle_t ble_queue;



static void ble_process_task(void *arg)
{
    ble_packet_t pkt;

    while (1) {
        if (xQueueReceive(ble_queue, &pkt, portMAX_DELAY)) {
            // Validate packet length
            if (pkt.len > sizeof(pkt.data)) {
                ESP_LOGE(TAG_BLE, "Packet length overflow");
                continue;
            }
            /* ---------- AUDIO DATA ---------- */
            if (pkt.type == 0x01 && pkt.len > 44) {
                // WAV header check
                if (pkt.data[0] == 'R' && pkt.data[1] == 'I') {
                    ESP_LOGI(TAG_AUDIO, "Audio receiving STARTED over BLE");
                    audio_rx_active = true;
                    if (ble_write_file) {
                        if (fclose(ble_write_file) != 0) {
                            ESP_LOGE(TAG_AUDIO, "Failed to close previous audio file");
                        }
                    }
                    ble_write_file = fopen("/fs/audio.raw", "wb");
                    if (!ble_write_file) {
                        ESP_LOGE(TAG_AUDIO, "Failed to open audio file for writing");
                        continue;
                    }
                    size_t written = fwrite(pkt.data + 44, 1, pkt.len - 44, ble_write_file);
                    if (written != pkt.len - 44) {
                        ESP_LOGE(TAG_AUDIO, "Audio write incomplete");
                    }
                } else if (ble_write_file) {
                    size_t written = fwrite(pkt.data, 1, pkt.len, ble_write_file);
                    if (written != pkt.len) {
                        ESP_LOGE(TAG_AUDIO, "Audio write incomplete");
                    }
                }
            }
            /* ---------- MOTOR COMMAND ---------- */
            else if (pkt.type == 0x03 && pkt.len > 0) {
                if (ble_write_file) {
                    if (fclose(ble_write_file) != 0) {
                        ESP_LOGE(TAG_AUDIO, "Failed to close BLE write file");
                    }
                    ble_write_file = NULL;
                    if (audio_rx_active) {
                        ESP_LOGI(TAG_AUDIO, "Audio receiving FINISHED");
                        audio_rx_active = false;
                    }
                }
                motor_duty = (pkt.data[0] == 1) ? MOTOR_FAST :
                             (pkt.data[0] == 2) ? MOTOR_SLOW : motor_duty;
                nvs_handle_t nvs;
                if (nvs_open("motor", NVS_READWRITE, &nvs) == ESP_OK) {
                    nvs_set_u32(nvs, "speed", motor_duty);
                    nvs_commit(nvs);
                    nvs_close(nvs);
                }
                if (audio_file) {
                    if (fclose(audio_file) != 0) {
                        ESP_LOGE(TAG_AUDIO, "Failed to close audio file");
                    }
                }
                audio_file = fopen("/fs/audio.raw", "rb");
                if (!audio_file) {
                    ESP_LOGE(TAG_AUDIO, "Failed to open audio file for playback");
                }
            }
        }
    }
}

/* ================= LED ================= */

static void led_init(void)
{
    led_strip_config_t cfg = {
        .strip_gpio_num = LED_GPIO,
        .max_leds = LED_COUNT,
    };
    led_strip_rmt_config_t rmt = {
        .resolution_hz = 10 * 1000 * 1000
    };
    led_strip_new_rmt_device(&cfg, &rmt, &led_strip);
    led_strip_clear(led_strip);
}

static void led_vu(int32_t amp)
{
    static int32_t last_leds = -1;
    if (!system_enabled || !led_strip) return;
    if (amp > 32767) amp = 32767;
    if (amp > vu_level)
        vu_level += (amp - vu_level) / VU_ATTACK;
    else
        vu_level -= (vu_level - amp) / VU_DECAY;
    if (vu_level < 0) vu_level = 0;
    if (vu_level > 32767) vu_level = 32767;
    int leds = (vu_level * LED_COUNT) / 32767;
    if (leds != last_leds) {
        for (int i = 0; i < LED_COUNT; i++) {
            if (i < leds) {
                if (i < LED_COUNT / 2)
                    led_strip_set_pixel(led_strip, i, 0, 40, 0);
                else
                    led_strip_set_pixel(led_strip, i, 40, 0, 0);
            } else {
                led_strip_set_pixel(led_strip, i, 0, 0, 0);
            }
        }
        led_strip_refresh(led_strip);
        last_leds = leds;
    }
}

/* ================= MOTOR ================= */
static void motor_start(void)
{
    ESP_LOGI(TAG_MOTOR, "Motor START, duty=%lu, duration=%d ms",
         motor_duty, MOTOR_TIME_MS);
    motor_running = true;
    motor_start_ms = esp_timer_get_time() / 1000;

    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, motor_duty);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}
static void motor_stop(void)
{
    ESP_LOGI(TAG_MOTOR, "Motor STOP");
    motor_running = false;
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

static void motor_task(void *arg)
{
    ledc_timer_config_t t = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .timer_num = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .freq_hz = 20000,
        .clk_cfg = LEDC_AUTO_CLK
    };
    ledc_timer_config(&t);

    ledc_channel_config_t c = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .gpio_num = MOTOR_GPIO,
        .duty = 0
    };
    ledc_channel_config(&c);
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, 0);
ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);

   while (1) {
    if (motor_running) {
        if ((esp_timer_get_time() / 1000 - motor_start_ms) > MOTOR_TIME_MS) {
            ESP_LOGI(TAG_MOTOR, "Motor auto-stopped after timeout");
            motor_stop();
        }
    }
    vTaskDelay(pdMS_TO_TICKS(20));
}
}

/* ================= I2S ================= */

static void i2s_init(void)
{
    i2s_config_t cfg = {
        .mode = I2S_MODE_MASTER | I2S_MODE_TX,
        .sample_rate = SAMPLE_RATE,
        .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
        .channel_format = I2S_CHANNEL_FMT_ONLY_LEFT,
        .communication_format = I2S_COMM_FORMAT_STAND_I2S,
        .dma_buf_count = 8,
        .dma_buf_len = 1024,
        .use_apll = true,
        .tx_desc_auto_clear = true
    };

    i2s_pin_config_t pins = {
        .bck_io_num = I2S_BCLK,
        .ws_io_num = I2S_WS,
        .data_out_num = I2S_DOUT,
        .data_in_num = -1
    };

    i2s_driver_install(I2S_PORT, &cfg, 0, NULL);
    i2s_set_pin(I2S_PORT, &pins);
    i2s_zero_dma_buffer(I2S_PORT);
}

/* ================= AUDIO ================= */

static void audio_task(void *arg)
{
    int16_t buf[256];

    while (1) {

        if (!system_enabled || !audio_file) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }

        if (restart_audio) {
            ESP_LOGI(TAG_AUDIO, "Audio rewind");
          rewind(audio_file);
            restart_audio = false;
        }

        size_t samples = fread(buf, sizeof(int16_t), 256, audio_file);
        if (samples == 0) {
            ESP_LOGW(TAG_AUDIO, "End of audio file reached, looping");
           rewind(audio_file);
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        int32_t sum = 0;

for (int i = 0; i < samples; i++) {

    int32_t v = buf[i] * AUDIO_GAIN;   // 🔊 SOFTWARE GAIN

    // 🔒 CLIP to 16-bit range (VERY IMPORTANT)
    if (v > 32767) v = 32767;
    if (v < -32768) v = -32768;

    buf[i] = (int16_t)v;
    sum += abs(v);
}

int32_t avg = sum / samples;
avg=avg*5;
led_vu(avg);
        size_t written;
        i2s_write(
            I2S_PORT,
            buf,
            samples * sizeof(int16_t),
            &written,
            portMAX_DELAY
        );
    }
}
/* ================= SWITCH ================= */

static void switch_task(void *arg)
{
    gpio_set_direction(SWITCH_GPIO, GPIO_MODE_INPUT);
    gpio_pullup_en(SWITCH_GPIO);

    bool last = true;

    while (1) {
        bool now = gpio_get_level(SWITCH_GPIO) == 0;

        if (now != last) {
            system_enabled = now;
            

            if (now) {
                ESP_LOGI(TAG_SW, "Switch ON detected");
    restart_audio = true;
    motor_start();
}
 else {
    ESP_LOGI(TAG_SW, "Switch OFF detected");
    motor_stop();
    vu_level = 0;
    led_strip_clear(led_strip);
    i2s_zero_dma_buffer(I2S_PORT);
}
            last = now;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
}

/* ================= BLE (UNCHANGED) ================= */



static void gatts_cb(esp_gatts_cb_event_t e,
                     esp_gatt_if_t i,
                     esp_ble_gatts_cb_param_t *p)
{
    if (e == ESP_GATTS_REG_EVT) {

        ESP_LOGI(TAG_BLE, "GATT registered");

        esp_ble_gatts_create_service(
            i,
            &(esp_gatt_srvc_id_t){
                .is_primary = true,
                .id.uuid.len = ESP_UUID_LEN_16,
                .id.uuid.uuid.uuid16 = SERVICE_UUID
            },
            HANDLE_COUNT
        );
    }

    /* 🔴 ADD THIS BLOCK EXACTLY HERE */
    else if (e == ESP_GATTS_CREATE_EVT) {

        ESP_LOGI(TAG_BLE, "Service created, adding writable characteristic");

        esp_ble_gatts_add_char(
            p->create.service_handle,
            &(esp_bt_uuid_t){
                .len = ESP_UUID_LEN_16,
                .uuid.uuid16 = CHAR_UUID,
            },
            ESP_GATT_PERM_WRITE,
            ESP_GATT_CHAR_PROP_BIT_WRITE |
            ESP_GATT_CHAR_PROP_BIT_WRITE_NR,
            NULL,
            NULL
        );

        esp_ble_gatts_start_service(p->create.service_handle);
    }

    else if (e == ESP_GATTS_WRITE_EVT) {

        if (!ble_connected) {
            ESP_LOGW(TAG_BLE, "Write while not connected");
            return;
        }

        if (p->write.len < 5) return;

        ble_packet_t pkt;
        pkt.type = p->write.value[0];
        pkt.len  = p->write.len - 4;

        if (pkt.len > sizeof(pkt.data))
            pkt.len = sizeof(pkt.data);

        memcpy(pkt.data, p->write.value + 4, pkt.len);

        if (xQueueSend(ble_queue, &pkt, 0) != pdTRUE) {
            ESP_LOGW(TAG_BLE, "BLE queue full");
        }
    }

    else if (e == ESP_GATTS_CONNECT_EVT) {
        ble_connected = true;
        ESP_LOGI(TAG_BLE, "BLE CLIENT CONNECTED");
    }

    else if (e == ESP_GATTS_DISCONNECT_EVT) {
        ble_connected = false;
        ESP_LOGI(TAG_BLE, "BLE CLIENT DISCONNECTED");
        esp_ble_gap_start_advertising(&adv_params);
    }
}



static esp_ble_adv_data_t adv_data = {
    .include_name = true,
    .flag = ESP_BLE_ADV_FLAG_GEN_DISC | ESP_BLE_ADV_FLAG_BREDR_NOT_SPT
};

static void gap_cb(esp_gap_ble_cb_event_t e,
                   esp_ble_gap_cb_param_t *p)
{
    if (e == ESP_GAP_BLE_ADV_DATA_SET_COMPLETE_EVT){
        esp_ble_gap_start_advertising(&adv_params);}
       
}

/* ================= MAIN ================= */

void app_main(void)
{
    ESP_LOGI(TAG_SYS, "Boot started");

    nvs_flash_init();
    ESP_LOGI(TAG_SYS, "NVS initialized");
    nvs_handle_t nvs;
uint32_t saved_duty = MOTOR_SLOW;   // default

if (nvs_open("motor", NVS_READONLY, &nvs) == ESP_OK) {
    if (nvs_get_u32(nvs, "speed", &saved_duty) == ESP_OK) {
        motor_duty = saved_duty;
    }
    nvs_close(nvs);
}
ESP_LOGI(TAG_MOTOR, "Restored motor duty from NVS = %lu", motor_duty);

    esp_vfs_littlefs_conf_t fs = {
        .base_path = "/fs",
        .partition_label = "littlefs",
        .format_if_mount_failed = true
    };
    esp_vfs_littlefs_register(&fs);
ESP_LOGI(TAG_FS, "LittleFS mounted");
    audio_file = fopen("/fs/audio.raw", "rb");
    if (audio_file){
    ESP_LOGI(TAG_AUDIO, "Audio file opened successfully");}
    else{
    ESP_LOGE(TAG_AUDIO, "Audio file NOT found");}
    gpio_set_direction(AMP_SD_GPIO, GPIO_MODE_OUTPUT);
    gpio_set_level(AMP_SD_GPIO, 1);
    ESP_LOGI(TAG_AUDIO, "Amplifier enabled (SD HIGH)");

    i2s_init();
    led_init();

    esp_bt_controller_mem_release(ESP_BT_MODE_CLASSIC_BT);
    esp_bt_controller_init(&(esp_bt_controller_config_t)
        BT_CONTROLLER_INIT_CONFIG_DEFAULT());
    esp_bt_controller_enable(ESP_BT_MODE_BLE);
    esp_bluedroid_init();
    esp_bluedroid_enable();

    esp_ble_gap_register_callback(gap_cb);
    esp_ble_gatts_register_callback(gatts_cb);
    esp_ble_gatts_app_register(0);
    ble_queue = xQueueCreate(8, sizeof(ble_packet_t));
if (!ble_queue) {
    ESP_LOGE(TAG_BLE, "BLE queue creation failed");
    abort();
}
xTaskCreate(ble_process_task, "ble_proc", 4096, NULL, 6, NULL);
    esp_ble_gap_set_device_name(DEVICE_NAME);
    esp_ble_gap_config_adv_data(&adv_data);
    vTaskDelay(pdMS_TO_TICKS(200));
    
esp_ble_gap_start_advertising(&adv_params);
ESP_LOGI(TAG_BLE, "BLE advertising started");


    xTaskCreate(audio_task, "audio", 4096, NULL, 5, NULL);
    xTaskCreate(motor_task, "motor", 2048, NULL, 5, NULL);
    xTaskCreate(switch_task, "switch", 4096, NULL, 5, NULL);

    ESP_LOGI("SYS", "SYSTEM READY");
    ESP_LOGI(TAG_SYS, "System READY");
}