#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void config_defaults(config_t *c)
{
    memset(c, 0, sizeof(*c));
    strcpy(c->model, DEFAULT_MODEL);
    strcpy(c->backend, DEFAULT_BACKEND);
    strcpy(c->voice, DEFAULT_VOICE);
    strcpy(c->lang, "zh");
    c->volume = 70;
    c->rotate = 90;
    c->search = true;
    c->echo = true;
}

bool config_complete(const config_t *c)
{
    return c->ssid[0] && c->key[0];
}

// Printable ASCII without spaces: what keys, model IDs and voice names are
// made of. Also keeps line breaks out of the HTTP Authorization header.
static bool is_token(const char *s)
{
    for (; *s; s++) {
        if (*s <= ' ' || *s > '~') return false;
    }
    return true;
}

static bool is_hex(const char *s)
{
    return strspn(s, "0123456789abcdefABCDEF") == strlen(s);
}

// A missing field is fine, a field of the wrong type or length is not.
static bool take_string(const cJSON *json, const char *name, char *out, size_t size)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(json, name);
    if (!item) return true;
    if (!cJSON_IsString(item) || strlen(item->valuestring) >= size) return false;
    strcpy(out, item->valuestring);
    return true;
}

static bool take_bool(const cJSON *json, const char *name, bool *out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(json, name);
    if (!item) return true;
    if (!cJSON_IsBool(item)) return false;
    *out = cJSON_IsTrue(item);
    return true;
}

static bool take_int(const cJSON *json, const char *name, int *out)
{
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(json, name);
    if (!item) return true;
    if (!cJSON_IsNumber(item) || item->valuedouble != item->valueint) return false;
    *out = item->valueint;
    return true;
}

static const char *apply(config_t *c, const cJSON *json)
{
    if (!take_string(json, "ssid", c->ssid, sizeof(c->ssid))) return "ssid";
    // WPA takes 8 to 63 characters or 64 hex digits, open networks none.
    if (!take_string(json, "password", c->password, sizeof(c->password))) return "password";
    size_t length = strlen(c->password);
    if ((length > 0 && length < 8) || (length == 64 && !is_hex(c->password))) return "password";

    if (!take_string(json, "key", c->key, sizeof(c->key)) || !is_token(c->key)) return "key";
    if (c->key[0] && strlen(c->key) < 20) return "key";
    if (!take_string(json, "model", c->model, sizeof(c->model)) || !c->model[0] || !is_token(c->model)) return "model";
    if (!take_string(json, "backend", c->backend, sizeof(c->backend)) || !c->backend[0] || !is_token(c->backend))
        return "backend";
    if (!take_string(json, "voice", c->voice, sizeof(c->voice)) || !c->voice[0] || !is_token(c->voice)) return "voice";
    if (!take_string(json, "prompt", c->prompt, sizeof(c->prompt))) return "prompt";
    if (!take_string(json, "greeting", c->greeting, sizeof(c->greeting))) return "greeting";
    if (!take_string(json, "lang", c->lang, sizeof(c->lang)) || (strcmp(c->lang, "zh") && strcmp(c->lang, "en")))
        return "lang";
    if (!take_int(json, "volume", &c->volume) || c->volume < 0 || c->volume > 100) return "volume";
    if (!take_int(json, "rotate", &c->rotate) || c->rotate < 0 || c->rotate > 270 || c->rotate % 90) return "rotate";
    if (!take_bool(json, "search", &c->search)) return "search";
    if (!take_bool(json, "camera", &c->camera)) return "camera";
    if (!take_bool(json, "echo", &c->echo)) return "echo";
    return NULL;
}

const char *config_apply(config_t *c, const cJSON *json)
{
    if (!cJSON_IsObject(json)) return "cfg";
    config_t *next = malloc(sizeof(*next));
    if (!next) return "memory";
    *next = *c;
    const char *bad = apply(next, json);
    if (!bad) *c = *next;
    memset(next, 0, sizeof(*next));
    free(next);
    return bad;
}

cJSON *config_describe(const config_t *c)
{
    char hint[5] = "";
    size_t length = strlen(c->key);
    if (length >= 4) snprintf(hint, sizeof(hint), "%s", c->key + length - 4);

    cJSON *json = cJSON_CreateObject();
    cJSON_AddStringToObject(json, "ssid", c->ssid);
    cJSON_AddBoolToObject(json, "has_password", c->password[0] != '\0');
    cJSON_AddBoolToObject(json, "has_key", c->key[0] != '\0');
    cJSON_AddStringToObject(json, "key_hint", hint);
    cJSON_AddStringToObject(json, "model", c->model);
    cJSON_AddStringToObject(json, "backend", c->backend);
    cJSON_AddStringToObject(json, "voice", c->voice);
    cJSON_AddStringToObject(json, "prompt", c->prompt);
    cJSON_AddStringToObject(json, "greeting", c->greeting);
    cJSON_AddStringToObject(json, "lang", c->lang);
    cJSON_AddNumberToObject(json, "volume", c->volume);
    cJSON_AddNumberToObject(json, "rotate", c->rotate);
    cJSON_AddBoolToObject(json, "search", c->search);
    cJSON_AddBoolToObject(json, "camera", c->camera);
    cJSON_AddBoolToObject(json, "echo", c->echo);
    return json;
}

cJSON *config_export(const config_t *c)
{
    cJSON *json = config_describe(c);
    cJSON_DeleteItemFromObject(json, "has_password");
    cJSON_DeleteItemFromObject(json, "has_key");
    cJSON_DeleteItemFromObject(json, "key_hint");
    cJSON_AddStringToObject(json, "password", c->password);
    cJSON_AddStringToObject(json, "key", c->key);
    return json;
}
