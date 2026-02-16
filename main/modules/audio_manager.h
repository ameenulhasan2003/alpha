/**
 * @file audio_manager.h
 * @brief Audio playback, VU meter, and file management.
 * 
 * Audio State Machine:
 * --------------------
 * States:
 *   - AUDIO_STATE_IDLE: No playback, system disabled
 *   - AUDIO_STATE_PLAYING: Active playback with VU meter
 *   - AUDIO_STATE_RX_WRITE: Receiving audio data from BLE
 * 
 * Transitions:
 *   IDLE -> PLAYING: On SWITCH_ON event
 *   PLAYING -> IDLE: On SWITCH_OFF event
 *   IDLE/PLAYING -> RX_WRITE: On audio_manager_prepare_write()
 *   RX_WRITE -> IDLE/PLAYING: On audio_manager_finish_write()
 * 
 * Buffer Management:
 * ------------------
 *   - DMA buffer: 256 samples (512 bytes), allocated once with malloc()
 *   - Never freed, owned by audio_manager
 * 
 * Concurrency:
 * ------------
 *   - audio_ctx.mutex protects: file handle, state, VU level, system_enabled
 *   - Mutex taken in event handlers and file operations
 * 
 * File Handle:
 * ------------
 *   - Single FILE* for read OR write, never both
 *   - Closed and reopened when switching modes
 */

#ifndef AUDIO_MANAGER_H
#define AUDIO_MANAGER_H

#include "esp_err.h"
#include "common/common_types.h"

/**
 * @brief Initialize Audio Manager, I2S Hardware, and Start Audio Task.
 * 
 * @return 
 *    - ESP_OK: Success
 *    - ESP_ERR_NO_MEM: Mutex or Task creation failed
 *    - ESP_FAIL: Hardware initialization failed
 */
esp_err_t audio_manager_init(void);

/**
 * @brief Prepare the system for writing a new audio file (re-opening in WB mode).
 * 
 * @return ESP_OK on success, ESP_FAIL if file could not be created.
 */
esp_err_t audio_manager_prepare_write(void);

/**
 * @brief Write chunk of audio data to file
 * @param data pointer to data
 * @param len length of data
 */
void audio_manager_write_chunk(const uint8_t *data, uint32_t len);

/**
 * @brief Finish writing and reopen for playback
 */
void audio_manager_finish_write(void);

/**
 * @brief Handle system events (switch ON/OFF)
 * @param evt pointer to system event
 */
void audio_manager_handle_event(sys_event_t *evt);

#endif // AUDIO_MANAGER_H
