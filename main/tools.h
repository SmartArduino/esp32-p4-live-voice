// Things the model may do to the board when asked. Add your own here: one
// entry in TOOLS_JSON and one branch in tools_execute().
#pragma once

#include "esp_err.h"

#include <stdbool.h>
#include <stddef.h>

extern const char TOOLS_JSON[];
extern const char TOOLS_INSTRUCTIONS[];

esp_err_t tools_execute(void *context, const char *name, const char *arguments, char *result, size_t capacity,
                        bool (*cancelled)(void *), void *cancel_context);
