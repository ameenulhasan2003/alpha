#ifndef AUDIO_MANAGER_H
#define AUDIO_MANAGER_H

#include "esp_err.h"
#include "common/common_types.h"

/**
 * @brief Initialize Audio Manager
 * @return ESP_OK on success
 */
esp_err_t audio_manager_init(void);

/**
 * @brief Handle System Events related to Audio
 * @param evt The system event
 */
void audio_manager_handle_event(sys_event_t *evt);

/**
 * @brief Prepare Audio for file writing (Stop playback, close file)
 * @return ESP_OK on success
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
