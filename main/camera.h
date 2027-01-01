// Pictures for the model: 1 frame per second from the 4 MP camera, scaled
// by the pixel accelerator and compressed by the hardware H.264 encoder.
#pragma once

#include "esp_err.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { PREVIEW_LONG = 240, PREVIEW_SHORT = 132 };       // what the screen shows of it

void camera_init(int rotate, bool on);
void camera_switch(bool on);
bool camera_on(void);

// The latest picture sent, RGB565. Returns its number, 0 before the first.
// out takes PREVIEW_LONG * PREVIEW_SHORT pixels; it is left alone when the
// number equals seen.
uint32_t camera_preview(uint32_t seen, uint16_t *out, int *width, int *height);

// Callbacks for live_esp32_config_t.
esp_err_t camera_capture(void *context, uint8_t *annex_b, size_t capacity, size_t *length);
void camera_close(void *context);
