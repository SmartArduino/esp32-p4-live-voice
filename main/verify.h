// Asks the API whether it accepts the key and knows the model.
#pragma once

#include <stddef.h>

// "ok", or what is wrong: "network" (the API cannot be reached), "key"
// (refused), "model" (unknown to this key), "scope" (the key works but may
// not read the model list, so the model is unchecked), "region", "busy"
// or "http_<status>".
void verify_key(const char *key, const char *model, char *code, size_t size);
