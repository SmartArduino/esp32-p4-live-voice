#include "tools.h"
#include "audio.h"

#include "cJSON.h"

#include <stdio.h>
#include <string.h>

const char TOOLS_JSON[] =
    "[{\"type\":\"function\",\"name\":\"set_volume\","
    "\"description\":\"Set the speaker volume of this device. Returns the new volume.\","
    "\"parameters\":{\"type\":\"object\",\"properties\":{"
    "\"percent\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":100,\"description\":\"Absolute volume\"},"
    "\"change\":{\"type\":\"integer\",\"minimum\":-100,\"maximum\":100,"
    "\"description\":\"Relative change, for louder or quieter\"}},"
    "\"additionalProperties\":false}}]";

const char TOOLS_INSTRUCTIONS[] =
    "Use set_volume when the user asks for a different speaker volume. Give either percent or change.";

static esp_err_t set_volume(const cJSON *arguments, char *result, size_t capacity)
{
    const cJSON *percent = cJSON_GetObjectItemCaseSensitive(arguments, "percent");
    const cJSON *change = cJSON_GetObjectItemCaseSensitive(arguments, "change");
    if (!cJSON_IsNumber(percent) && !cJSON_IsNumber(change)) return ESP_ERR_INVALID_ARG;
    audio_volume(cJSON_IsNumber(percent) ? percent->valueint : audio_get_volume() + change->valueint);
    snprintf(result, capacity, "{\"percent\":%d}", audio_get_volume());
    return ESP_OK;
}

esp_err_t tools_execute(void *context, const char *name, const char *arguments, char *result, size_t capacity,
                        bool (*cancelled)(void *), void *cancel_context)
{
    (void)context;
    if (cancelled(cancel_context)) return ESP_ERR_INVALID_STATE;
    cJSON *json = cJSON_Parse(arguments);
    esp_err_t err = ESP_ERR_NOT_FOUND;
    if (!strcmp(name, "set_volume")) err = set_volume(json, result, capacity);
    cJSON_Delete(json);
    return err;
}
