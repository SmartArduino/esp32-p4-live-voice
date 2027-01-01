#include "verify.h"

#include "cJSON.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"

#include <stdio.h>
#include <string.h>

enum { BODY = 4096 };

static const char *TAG = "verify";

static void explain(int status, const char *body, char *code, size_t size)
{
    char reason[48] = "";
    cJSON *json = cJSON_Parse(body);
    const cJSON *item = cJSON_GetObjectItemCaseSensitive(cJSON_GetObjectItemCaseSensitive(json, "error"), "code");
    if (cJSON_IsString(item)) snprintf(reason, sizeof(reason), "%s", item->valuestring);
    cJSON_Delete(json);
    ESP_LOGI(TAG, "HTTP %d %s", status, reason);

    const char *result = NULL;
    if (status == 200) result = "ok";
    else if (!strcmp(reason, "unsupported_country_region_territory")) result = "region";
    else if (status == 401) result = "key";
    else if (status == 403) result = "scope";
    else if (status == 404) result = "model";
    else if (status == 429 || status >= 500) result = "busy";
    if (result) snprintf(code, size, "%s", result);
    else snprintf(code, size, "http_%d", status);
}

void verify_key(const char *key, const char *model, char *code, size_t size)
{
    snprintf(code, size, "network");
    char url[128], bearer[280];
    // Model names reach this point as printable ASCII, see config.c.
    for (const char *s = model; *s; s++) {
        if (strchr("/?#%&\\", *s)) {
            snprintf(code, size, "model");
            return;
        }
    }
    snprintf(url, sizeof(url), "https://api.openai.com/v1/models/%s", model);
    const esp_http_client_config_t config = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 15000,
        .disable_auto_redirect = true,      // the key goes to this host only
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
    };
    esp_http_client_handle_t client = esp_http_client_init(&config);
    char *body = heap_caps_calloc(1, BODY + 1, MALLOC_CAP_SPIRAM);
    if (client && body) {
        snprintf(bearer, sizeof(bearer), "Bearer %s", key);
        esp_http_client_set_header(client, "Authorization", bearer);
        esp_err_t err = esp_http_client_open(client, 0);
        if (err == ESP_OK && esp_http_client_fetch_headers(client) >= 0) {
            esp_http_client_read_response(client, body, BODY);
            explain(esp_http_client_get_status_code(client), body, code, size);
        } else {
            ESP_LOGW(TAG, "api.openai.com not reached: %s", esp_err_to_name(err));
        }
        memset(bearer, 0, sizeof(bearer));
    }
    if (client) esp_http_client_cleanup(client);
    heap_caps_free(body);
}
