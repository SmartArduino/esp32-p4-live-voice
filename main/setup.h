// Commands the setup page sends once the channel is trusted. JSON in, JSON
// out. Everything that touches hardware is behind setup_io_t, so the host
// tests and the browser interop test run this exact code.
#pragma once

#include "config.h"

typedef struct {
    char ssid[SSID_MAX + 1];
    int rssi;
    bool secure;
} setup_network_t;

typedef struct {
    void *context;
    void (*send)(void *context, const char *json);
    // Fills list with the networks in range and returns how many.
    int (*scan)(void *context, setup_network_t *list, int max);
    bool (*save)(void *context, const config_t *config);
    // Wipes the flash the settings were in, no remains of the key.
    bool (*erase)(void *context);
    // Joins the network and asks the API about key and model. Writes one of
    // the codes in docs/PROTOCOL.md: "ok", "wifi", "network", "key", ...
    void (*test)(void *context, const config_t *config, char *code, size_t size);
    void (*restart)(void *context);
} setup_io_t;

// config is the edited copy, not the one a running call uses.
void setup_handle(const setup_io_t *io, config_t *config, const char *text, size_t length);

// Tells the page that the owner pressed "match" on the board.
void setup_greet(const setup_io_t *io);
