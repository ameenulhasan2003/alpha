/**
 * @file audio_manager.h
 * @brief High-level management of audio playback, recording, and VU meter logic.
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
 * @brief Handle system events dispatched by the System Controller.
 * 
 * @param evt Pointer to the event to process. Checked with configASSERT.
 */
void audio_manager_handle_event(sys_event_t *evt);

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

#endif // AUDIO_MANAGER_H
