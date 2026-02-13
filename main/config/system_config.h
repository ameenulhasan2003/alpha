#ifndef SYSTEM_CONFIG_H
#define SYSTEM_CONFIG_H

#include <stdint.h>
#include "driver/gpio.h"
#include "driver/i2s.h"

/* ================= CONFIGURATION & CONSTANTS ================= */

/**
 * @section System Configuration
 */
#define DEVICE_NAME         "ESP32_PRO_SYSTEM" 
#define MEM_MONITOR_INTERVAL_MS 10000 // 10 seconds

/**
 * @section Hardware Assignments (GPIO)
 */
#define MOTOR_PWM_PIN       4
#define SWITCH_INPUT_PIN    5
#define SWITCH_DEBOUNCE_MS  150       // Rugged industrial debounce
#define LED_STRIP_PIN       18
#define AMP_SD_PIN          17  // Amplifier Shutdown/Enable

// I2S Bus Pins
#define I2S_BCLK_PIN        11
#define I2S_WS_PIN          12
#define I2S_DOUT_PIN        10

/**
 * @section Audio Subsystem
 */
#define AUDIO_SAMPLE_RATE   8000
#define I2S_PORT_NUM        I2S_NUM_0
#define AUDIO_GAIN_DEFAULT  4  

/**
 * @section Motor Subsystem
 */
#define MOTOR_FAST_DUTY     800
#define MOTOR_SLOW_DUTY     300
#define MOTOR_RUN_TIME_MS   1000

// LEDC Peripheral Settings
#define LEDC_TIMER          LEDC_TIMER_0
#define LEDC_MODE           LEDC_LOW_SPEED_MODE
#define LEDC_CHANNEL        LEDC_CHANNEL_0
#define LEDC_DUTY_RES       LEDC_TIMER_10_BIT
#define LEDC_FREQUENCY_HZ   20000

/**
 * @section LED & UI Subsystem
 */
#define LED_COUNT           4
#define LED_RMT_RES_HZ      (10 * 1000 * 1000)
#define VU_ATTACK_FACTOR    6
#define VU_DECAY_FACTOR     2
#define VU_MAX_VAL          32767

/**
 * @section Connectivity (BLE)
 */
#define BLE_SERVICE_UUID    0x00FF
#define BLE_CHAR_UUID       0xFF01
#define BLE_HANDLE_COUNT    4

/**
 * @section Storage & Filesystem
 */
#define FS_BASE_PATH        "/fs"
#define AUDIO_FILE_PATH     "/fs/audio.raw"

#endif // SYSTEM_CONFIG_H
