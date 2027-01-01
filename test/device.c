// A board without hardware: the real link.c, setup.c and config.c behind
// stdin and stdout. test/interop.mjs runs the real web/link.js against it.
//
// Records both ways: kind (1 byte), length (2 bytes, little endian), data.
//   in:  F packet   M frame size (2 bytes)   Y accept the code   X new connection
//   out: F packet   C code (4 bytes)   E packet refused   S saved settings (JSON)   R restart
#include "link.h"
#include "setup.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static link_t *channel;
static setup_io_t io;
static config_t config;

static void put(char kind, const void *data, size_t length)
{
    uint8_t head[3] = {(uint8_t)kind, (uint8_t)length, (uint8_t)(length >> 8)};
    if (fwrite(head, 1, 3, stdout) != 3 || fwrite(data, 1, length, stdout) != length) exit(2);
    fflush(stdout);
}

static void random_bytes(void *context, uint8_t *out, size_t length)
{
    static FILE *file;
    (void)context;
    if (!file) file = fopen("/dev/urandom", "rb");
    if (!file || fread(out, 1, length, file) != length) exit(3);
}

static bool send_frame(void *context, const uint8_t *frame, size_t length)
{
    (void)context;
    put('F', frame, length);
    return true;
}

static void show_code(void *context, uint32_t code)
{
    (void)context;
    uint8_t bytes[4] = {(uint8_t)code, (uint8_t)(code >> 8), (uint8_t)(code >> 16), (uint8_t)(code >> 24)};
    put('C', bytes, 4);
}

static void on_message(void *context, const char *text, size_t length)
{
    (void)context;
    setup_handle(&io, &config, text, length);
}

static void send_json(void *context, const char *json)
{
    (void)context;
    if (!link_send(channel, json)) exit(4);
}

static int scan(void *context, setup_network_t *list, int max)
{
    (void)context;
    static const setup_network_t found[] = {
        {"HomeNet-5G", -48, true}, {"客厅 2.4G", -61, true}, {"Cafe \"Guest\"", -77, false},
    };
    int count = max < 3 ? max : 3;
    memcpy(list, found, (size_t)count * sizeof(*list));
    return count;
}

static bool save(void *context, const config_t *c)
{
    (void)context;
    cJSON *json = config_export(c);
    char *text = cJSON_PrintUnformatted(json);
    put('S', text, strlen(text));
    cJSON_free(text);
    cJSON_Delete(json);
    return true;
}

static bool erase(void *context)
{
    (void)context;
    put('S', "{}", 2);
    return true;
}

static void test(void *context, const config_t *c, char *code, size_t size)
{
    (void)context;
    const char *result = !strcmp(c->ssid, "HomeNet-5G") ? (strstr(c->key, "good") ? "ok" : "key") : "wifi";
    snprintf(code, size, "%s", result);
}

static void restart(void *context)
{
    (void)context;
    put('R', "", 0);
}

int main(void)
{
    config_defaults(&config);
    io = (setup_io_t){
        .send = send_json, .scan = scan, .save = save, .erase = erase, .test = test, .restart = restart,
    };
    const link_io_t link_io = {.random = random_bytes, .send = send_frame, .code = show_code, .message = on_message};
    channel = link_create(&link_io);
    static uint8_t data[65536];
    uint8_t head[3];
    while (fread(head, 1, 3, stdin) == 3) {
        size_t length = (size_t)head[1] | (size_t)head[2] << 8;
        if (fread(data, 1, length, stdin) != length) return 5;
        uint8_t *exact = malloc(length ? length : 1);       // lets the sanitizer see overreads
        memcpy(exact, data, length);
        if (head[0] == 'F') {
            if (!link_receive(channel, exact, length)) put('E', "", 0);
        } else if (head[0] == 'M') {
            link_set_frame(channel, (size_t)exact[0] | (size_t)exact[1] << 8);
        } else if (head[0] == 'Y') {
            if (link_accept(channel)) setup_greet(&io);
            else put('E', "", 0);
        } else if (head[0] == 'X') {
            link_reset(channel);
        }
        free(exact);
    }
    link_destroy(channel);
    return 0;
}
