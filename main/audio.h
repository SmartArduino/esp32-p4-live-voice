// Speaker and microphone of the board as the Live SDK wants them: 24 kHz,
// 16-bit mono, both directions at once.
#pragma once

#include "esp_err.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// Once, after board_init(). echo: remove the speaker's sound from the
// microphone signal, so the model can be interrupted while it speaks.
esp_err_t audio_init(bool echo, int volume);
void audio_volume(int percent);
int audio_get_volume(void);
// Loudest sample since the last call, 0..32767: microphone and speaker.
void audio_levels(int *heard, int *played);

// Callbacks for live_esp32_config_t.
esp_err_t audio_open(void *context);
void audio_close(void *context);
esp_err_t audio_read(void *context, int16_t *pcm, size_t samples);
esp_err_t audio_write(void *context, const int16_t *pcm, size_t samples);
