// The setup page's way in: a GATT service that only exists while the setup
// screen is open. All traffic goes through link.c.
#pragma once

#include "config.h"

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    BLE_OFF,
    BLE_STARTING,
    BLE_WAITING,            // advertising
    BLE_PAIRING,            // a page connected, keys are being agreed
    BLE_COMPARE,            // show the code and ask
    BLE_TRUSTED,            // the page may read and change the settings
    BLE_TESTING,            // trying Wi-Fi and the key
    BLE_FAILED,             // Bluetooth did not start
} ble_stage_t;

typedef struct {
    ble_stage_t stage;
    uint32_t code;          // six digits, valid in BLE_COMPARE
    bool changed;           // settings were saved: restart to use them
    char name[24];
} ble_status_t;

// config: the settings in use. They are copied, edits go to flash only.
void ble_open(const config_t *config);
void ble_shut(void);
void ble_answer(uint32_t code, bool match);
void ble_status(ble_status_t *out);
