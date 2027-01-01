// Wi-Fi through the module's built-in 2.4 / 5 GHz radio.
#pragma once

#include "setup.h"

#include <stdbool.h>

bool net_start(void);               // false: the wireless module did not start
bool net_ready(void);
bool net_connected(void);
const char *net_ip(void);           // "" while offline
const char *net_ssid(void);         // network in use, "" when none

void net_join(const char *ssid, const char *password);
// Waits until the network given to net_join() is up. Blocks.
bool net_wait(int timeout_ms);
// One row per network name, strongest first. Blocks for a few seconds.
int net_scan(setup_network_t *list, int max);

// TLS checks certificate dates. Starts from the build date, then asks NTP.
void net_clock_init(void);
bool net_clock_wait(int timeout_ms);
