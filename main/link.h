// Encrypted channel between the setup page in the browser and the board.
//
// Web Bluetooth gives a page no say in how the radio link is paired, so the
// two ends agree on keys themselves, the way Bluetooth's own "numeric
// comparison" does: an ECDH exchange, a commitment that stops anyone in the
// middle from steering the result, and a six-digit number that the owner
// compares on both screens. docs/PROTOCOL.md describes every byte.
//
// No hardware access here, this file is also built by the host tests.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    LINK_VERSION = 1,
    LINK_MESSAGE_MAX = 6 * 1024,    // one complete message, before splitting
    LINK_FRAME_MIN = 20,            // payload of a BLE packet at the smallest MTU
};

typedef struct link link_t;

typedef struct {
    void *context;
    void (*random)(void *context, uint8_t *out, size_t length);
    // One BLE packet to the page. False when it could not be queued.
    bool (*send)(void *context, const uint8_t *frame, size_t length);
    // Show this number and ask the owner to compare it.
    void (*code)(void *context, uint32_t code);
    // A decrypted message, NUL terminated. Only called after link_accept().
    void (*message)(void *context, const char *text, size_t length);
} link_io_t;

link_t *link_create(const link_io_t *io);
void link_destroy(link_t *link);

// Forgets all keys. Call on every new connection.
void link_reset(link_t *link);

// Largest packet the connection carries, MTU - 3.
void link_set_frame(link_t *link, size_t size);

// Feed one received packet. False on a protocol violation: drop the connection.
bool link_receive(link_t *link, const uint8_t *frame, size_t length);

// The owner confirmed that both numbers match. Nothing sent by the page is
// looked at before this.
bool link_accept(link_t *link);
bool link_ready(const link_t *link);

// Encrypts and sends a message. Fails until the link is ready.
bool link_send(link_t *link, const char *text);
