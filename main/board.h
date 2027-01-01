// ESPP4-A DevKit screen and touch.
#pragma once

#include "esp_err.h"

#include <stdbool.h>
#include <stdint.h>

esp_err_t board_init(void);

// Hold this lock for LVGL calls outside LVGL callbacks. Zero waits for ever.
bool board_lock(uint32_t timeout_ms);
void board_unlock(void);
