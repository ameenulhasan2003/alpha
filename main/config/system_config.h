#ifndef SYSTEM_CONFIG_H
#define SYSTEM_CONFIG_H

#include <stdint.h>
#include "driver/gpio.h"
#include "driver/i2s.h"

/* ================= SYSTEM ARCHITECTURE ================= */

/**
 * @section Task Model
 * 
 * The system consists of 4 FreeRTOS tasks:
 * 
 * 1. sys_task (sys_controller)
 *    - Priority: 5
 *    - Stack: 4096 bytes
 *    - Role: Event dispatcher, system health monitoring, state management
 *    - Blocks on: sys_queue (1000ms timeout)
 * 
 * 2. audio_task (audio_manager)
 *    - Priority: 5
 *    - Stack: 4096 bytes
 *    - Role: Audio playback loop, VU meter processing, LED visualization
 *    - Blocks on: audio_ctx.mutex, fread()
 * 
 * 3. motor_task (motor_controller)
 *    - Priority: 5
 *    - Stack: 2048 bytes
 *    - Role: Motor timeout monitoring
 *    - Blocks on: vTaskDelay(20ms)
 * 
 * 4. ble_proc (ble_service)
 *    - Priority: 6 (highest)
 *    - Stack: 4096 bytes
 *    - Role: BLE packet processing, audio upload coordination, motor command routing
 *    - Blocks on: ble_queue (1000ms timeout)
 * 
 * @section Concurrency Primitives
 * 
 * Queues:
 *   - sys_queue: 10 events (sys_event_t), owned by sys_controller
 *   - ble_queue: 8 packets (ble_packet_t), owned by ble_service
 * 
 * Mutexes:
 *   - audio_ctx.mutex: Protects audio context (file, state, VU level)
 *   - motor_ctx.mutex: Protects motor context (state, duty, start_time)
 * 
 * ISR Context:
 *   - GATTS callbacks write to ble_queue (from Bluetooth stack ISR)
 *   - GPIO ISR (switch) sends events to sys_queue
 * 
 * @section Memory Allocation
 * 
 * All buffers allocated once at init, never freed:
 *   - Audio DMA buffer: 512 bytes (256 samples × 2 bytes)
 *   - BLE packet buffer: 515 bytes (type + len + 512 data), stack-allocated
 *   - Queue storage: Managed by FreeRTOS
 */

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
