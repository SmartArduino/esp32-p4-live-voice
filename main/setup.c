#include "setup.h"

#include <stdlib.h>
#include <string.h>

enum { NETWORKS = 20 };

static void send(const setup_io_t *io, cJSON *json)
{
    char *text = cJSON_PrintUnformatted(json);
    if (text) io->send(io->context, text);
    cJSON_free(text);
    cJSON_Delete(json);
}

static cJSON *reply(const cJSON *request, const char *error)
{
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(request, "id");
    cJSON *json = cJSON_CreateObject();
    cJSON_AddNumberToObject(json, "id", cJSON_IsNumber(id) ? id->valuedouble : 0);
    cJSON_AddBoolToObject(json, "ok", !error);
    if (error) cJSON_AddStringToObject(json, "error", error);
    return json;
}

void setup_greet(const setup_io_t *io)
{
    cJSON *json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "event", "ready");
    send(io, json);
}

static void scan(const setup_io_t *io, const cJSON *request)
{
    setup_network_t *list = calloc(NETWORKS, sizeof(*list));
    int count = list ? io->scan(io->context, list, NETWORKS) : 0;
    cJSON *json = reply(request, NULL);
    cJSON *array = cJSON_AddArrayToObject(json, "networks");
    for (int i = 0; i < count; i++) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "ssid", list[i].ssid);
        cJSON_AddNumberToObject(item, "rssi", list[i].rssi);
        cJSON_AddBoolToObject(item, "secure", list[i].secure);
        cJSON_AddItemToArray(array, item);
    }
    free(list);
    send(io, json);
}

static void save(const setup_io_t *io, config_t *config, const cJSON *request)
{
    config_t *next = malloc(sizeof(*next));
    const char *bad = "memory";
    if (next) {
        *next = *config;
        bad = config_apply(next, cJSON_GetObjectItemCaseSensitive(request, "config"));
        if (!bad && !io->save(io->context, next)) bad = "storage";
        if (!bad) *config = *next;
        memset(next, 0, sizeof(*next));
        free(next);
    }
    cJSON *json = reply(request, bad);
    cJSON_AddItemToObject(json, "config", config_describe(config));
    send(io, json);
}

void setup_handle(const setup_io_t *io, config_t *config, const char *text, size_t length)
{
    cJSON *request = cJSON_ParseWithLength(text, length);
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(request, "cmd");
    const char *command = cJSON_IsString(item) ? item->valuestring : "";

    if (!strcmp(command, "read")) {
        cJSON *json = reply(request, NULL);
        cJSON_AddItemToObject(json, "config", config_describe(config));
        send(io, json);
    } else if (!strcmp(command, "scan")) {
        scan(io, request);
    } else if (!strcmp(command, "save")) {
        save(io, config, request);
    } else if (!strcmp(command, "test")) {
        char code[24] = "network";
        if (!config_complete(config)) strcpy(code, config->ssid[0] ? "no_key" : "no_wifi");
        else io->test(io->context, config, code, sizeof(code));
        cJSON *json = reply(request, NULL);
        cJSON_AddStringToObject(json, "result", code);
        send(io, json);
    } else if (!strcmp(command, "erase")) {
        bool ok = io->erase(io->context);
        if (ok) config_defaults(config);
        cJSON *json = reply(request, ok ? NULL : "storage");
        cJSON_AddItemToObject(json, "config", config_describe(config));
        send(io, json);
    } else if (!strcmp(command, "restart")) {
        send(io, reply(request, NULL));
        io->restart(io->context);
    } else {
        send(io, reply(request, "command"));
    }
    // cJSON keeps its own copy of the key.
    item = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(request, "config"), "key");
    if (cJSON_IsString(item)) memset(item->valuestring, 0, strlen(item->valuestring));
    cJSON_Delete(request);
}
