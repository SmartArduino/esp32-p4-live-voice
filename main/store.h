// The settings in NVS.
#pragma once

#include "config.h"

void store_load(config_t *config);          // defaults when nothing is stored
bool store_save(const config_t *config);
bool store_erase(void);
