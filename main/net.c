#include "net.h"

#include "esp_app_desc.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "live_esp32.h"

#include <stdio.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>

static const char *TAG = "net";

static volatile bool connected, scanning, synced;
static bool ready;
static char ip[16];
static char ssid[SSID_MAX + 1], password[PASSWORD_MAX + 1];

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        if (connected) live_esp32_network_changed(false);
        connected = false;
        ip[0] = '\0';
        if (ssid[0] && !scanning) esp_wifi_connect();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *event = data;
        esp_ip4addr_ntoa(&event->ip_info.ip, ip, sizeof(ip));
        connected = true;
        live_esp32_network_changed(true);
        ESP_LOGI(TAG, "Connected, address %s", ip);
    }
}

bool net_ready(void)
{
    return ready;
}

bool net_connected(void)
{
    return connected;
}

const char *net_ip(void)
{
    return ip;
}

const char *net_ssid(void)
{
    return ssid;
}

bool net_start(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    ESP_ERROR_CHECK(esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_event, NULL, NULL));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_event, NULL, NULL));

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    esp_err_t err = esp_wifi_init(&init);
    if (err == ESP_OK) err = esp_wifi_set_storage(WIFI_STORAGE_RAM);
    if (err == ESP_OK) err = esp_wifi_set_mode(WIFI_MODE_STA);
    if (err == ESP_OK) err = esp_wifi_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "The wireless module did not start: %s", esp_err_to_name(err));
        return false;
    }
    esp_wifi_set_ps(WIFI_PS_NONE);
    ready = true;
    return true;
}

static void apply(void)
{
    wifi_config_t config = {0};
    // Both fields may be filled completely, without a terminator.
    memcpy(config.sta.ssid, ssid, strnlen(ssid, sizeof(config.sta.ssid)));
    memcpy(config.sta.password, password, strnlen(password, sizeof(config.sta.password)));
    esp_wifi_set_config(WIFI_IF_STA, &config);
    memset(&config, 0, sizeof(config));
    esp_wifi_connect();
}

void net_join(const char *name, const char *secret)
{
    if (!ready) return;
    ssid[0] = '\0';                 // keeps on_event from reconnecting to the old one
    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(200));
    connected = false;
    ip[0] = '\0';
    snprintf(password, sizeof(password), "%s", secret);
    snprintf(ssid, sizeof(ssid), "%s", name);
    if (ssid[0]) apply();
}

bool net_wait(int timeout_ms)
{
    for (int waited = 0; !connected && waited < timeout_ms; waited += 100) vTaskDelay(pdMS_TO_TICKS(100));
    return connected;
}

int net_scan(setup_network_t *list, int max)
{
    static wifi_ap_record_t records[40];
    if (!ready) return 0;
    // A scan cannot run while the driver is busy retrying a connection.
    scanning = true;
    if (!connected) {
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    uint16_t found = sizeof(records) / sizeof(records[0]);
    esp_err_t err = esp_wifi_scan_start(NULL, true);
    if (err == ESP_OK) err = esp_wifi_scan_get_ap_records(&found, records);
    scanning = false;
    if (!connected && ssid[0]) esp_wifi_connect();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "Scan failed: %s", esp_err_to_name(err));
        return 0;
    }
    int count = 0;
    for (int i = 0; i < found && count < max; i++) {
        const char *name = (const char *)records[i].ssid;
        bool skip = !name[0];       // hidden
        for (int j = 0; j < count; j++) skip |= !strcmp(list[j].ssid, name);
        if (skip) continue;
        snprintf(list[count].ssid, sizeof(list[count].ssid), "%s", name);
        list[count].rssi = records[i].rssi;
        list[count].secure = records[i].authmode != WIFI_AUTH_OPEN;
        count++;
    }
    return count;
}

static void on_sync(struct timeval *now)
{
    (void)now;
    synced = true;
}

void net_clock_init(void)
{
    setenv("TZ", "UTC0", 1);
    tzset();
    const esp_app_desc_t *app = esp_app_get_description();
    char text[40];
    struct tm built = {0};
    snprintf(text, sizeof(text), "%s %s", app->date, app->time);
    if (strptime(text, "%b %d %Y %H:%M:%S", &built)) {
        struct timeval start = {.tv_sec = mktime(&built)};
        if (time(NULL) < start.tv_sec) settimeofday(&start, NULL);
    }
    esp_sntp_config_t config = ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(
        3, ESP_SNTP_SERVER_LIST("pool.ntp.org", "time.cloudflare.com", "ntp.aliyun.com"));
    config.sync_cb = on_sync;
    esp_netif_sntp_init(&config);
}

bool net_clock_wait(int timeout_ms)
{
    for (int waited = 0; !synced && waited < timeout_ms; waited += 100) vTaskDelay(pdMS_TO_TICKS(100));
    return synced;
}
