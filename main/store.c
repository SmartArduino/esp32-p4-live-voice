#include "store.h"

#include "esp_log.h"
#include "nvs.h"
#include "nvs_flash.h"

#include <stdlib.h>
#include <string.h>

static const char *TAG = "store";

void store_load(config_t *config)
{
    config_defaults(config);
    nvs_handle_t nvs;
    if (nvs_open("live", NVS_READONLY, &nvs) != ESP_OK) return;
    size_t length = 0;
    char *text = NULL;
    if (nvs_get_blob(nvs, "config", NULL, &length) == ESP_OK && length) text = malloc(length);
    if (text && nvs_get_blob(nvs, "config", text, &length) == ESP_OK) {
        cJSON *json = cJSON_ParseWithLength(text, length);
        const char *bad = config_apply(config, json);
        if (bad) ESP_LOGW(TAG, "Stored settings are damaged (%s), using defaults", bad);
        cJSON_Delete(json);
    }
    if (text) memset(text, 0, length);
    free(text);
    nvs_close(nvs);
}

bool store_save(const config_t *config)
{
    cJSON *json = config_export(config);
    char *text = cJSON_PrintUnformatted(json);
    cJSON_Delete(json);
    if (!text) return false;
    nvs_handle_t nvs;
    esp_err_t err = nvs_open("live", NVS_READWRITE, &nvs);
    if (err == ESP_OK) {
        err = nvs_set_blob(nvs, "config", text, strlen(text));
        if (err == ESP_OK) err = nvs_commit(nvs);
        nvs_close(nvs);
    }
    memset(text, 0, strlen(text));
    cJSON_free(text);
    if (err != ESP_OK) ESP_LOGE(TAG, "Saving failed: %s", esp_err_to_name(err));
    return err == ESP_OK;
}

// NVS only marks replaced entries as deleted, the bytes stay readable in the
// flash until their page is reused. So erase the whole partition.
bool store_erase(void)
{
    esp_err_t err = nvs_flash_erase();
    if (err == ESP_OK) err = nvs_flash_init();
    if (err != ESP_OK) ESP_LOGE(TAG, "Erasing failed: %s", esp_err_to_name(err));
    return err == ESP_OK;
}
