// What the owner sets on the Bluetooth setup page. No hardware access here,
// this file is also built by the host tests.
#pragma once

#include "cJSON.h"

#include <stdbool.h>
#include <stddef.h>

enum {
    SSID_MAX = 32,
    PASSWORD_MAX = 64,
    KEY_MAX = 250,
    NAME_MAX_LEN = 63,
    PROMPT_MAX = 2000,
    GREETING_MAX = 200,
};

#define DEFAULT_MODEL "gpt-live-1.2"
#define DEFAULT_BACKEND "gpt-6-luna"
#define DEFAULT_VOICE "marin"

typedef struct {
    char ssid[SSID_MAX + 1];
    char password[PASSWORD_MAX + 1];
    char key[KEY_MAX + 1];
    char model[NAME_MAX_LEN + 1];
    char backend[NAME_MAX_LEN + 1];     // answers what the voice model hands over
    char voice[NAME_MAX_LEN + 1];
    char prompt[PROMPT_MAX + 1];        // empty: the built-in one
    char greeting[GREETING_MAX + 1];    // empty: wait for the user to speak
    char lang[3];                       // screen language, "zh" or "en"
    int volume;                         // 0..100
    int rotate;                         // camera: 0, 90, 180 or 270 degrees
    bool search;                        // let the backend search the web
    bool camera;                        // camera on when a call starts
    bool echo;                          // echo cancellation
} config_t;

void config_defaults(config_t *c);

// Ready to start a call: network and key are known.
bool config_complete(const config_t *c);

// Copies the fields present in json. On a bad value *c stays untouched and
// the name of the offending field is returned, NULL means success.
const char *config_apply(config_t *c, const cJSON *json);

// The settings as shown on the setup page. Never contains the key or the
// Wi-Fi password: has_key and key_hint (last four characters) stand in.
cJSON *config_describe(const config_t *c);

// Everything including the secrets, for the flash. config_apply() reads it back.
cJSON *config_export(const config_t *c);
