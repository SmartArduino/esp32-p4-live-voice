#include "ble.h"
#include "link.h"
#include "net.h"
#include "setup.h"
#include "store.h"
#include "verify.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "host/ble_hs.h"
#include "host/util/util.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

#include <stdio.h>
#include <string.h>

enum {
    FRAME_MAX = 512,
    QUEUE = 32,
    PAIR_MS = 90 * 1000,        // from connecting to a confirmed code
    IDLE_MS = 10 * 60 * 1000,   // a trusted page that says nothing
    WIFI_MS = 25 * 1000,
};

typedef enum { EV_FRAME, EV_CONNECT, EV_DISCONNECT, EV_MTU, EV_SYNC, EV_ANSWER, EV_OPEN, EV_SHUT } kind_t;
typedef struct {
    uint8_t kind;
    bool match;
    uint16_t conn, length;
    uint32_t value;
    uint8_t data[FRAME_MAX];
} event_t;

static const char *TAG = "ble";

// 7b1f0001-5c2a-4d0e-9a61-9d3c4f2e8a10 and its two characteristics, as in
// web/index.html and docs/PROTOCOL.md.
#define UUID(n) BLE_UUID128_INIT(0x10, 0x8a, 0x2e, 0x4f, 0x3c, 0x9d, 0x61, 0x9a, 0x0e, 0x4d, 0x2a, 0x5c, n, 0x00, 0x1f, 0x7b)
static const ble_uuid128_t service_uuid = UUID(0x01), rx_uuid = UUID(0x02), tx_uuid = UUID(0x03);

static QueueHandle_t queue;
static portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;
static ble_status_t status;
static uint16_t tx_handle;
static uint8_t own_addr_type;
static volatile uint16_t conn = BLE_HS_CONN_HANDLE_NONE;    // written by the setup task
static bool open_, synced;
static link_t *channel;
static config_t edited;
static setup_io_t io;
static TickType_t deadline;

static void set_stage(ble_stage_t stage, uint32_t code)
{
    portENTER_CRITICAL(&mux);
    status.stage = stage;
    status.code = code;
    portEXIT_CRITICAL(&mux);
}

static bool post(kind_t kind, uint16_t from, uint32_t value, bool match)
{
    // Half a kilobyte each, too much for the caller's stack.
    event_t *event = heap_caps_calloc(1, sizeof(*event), MALLOC_CAP_SPIRAM);
    if (!event) return false;
    event->kind = kind;
    event->conn = from;
    event->value = value;
    event->match = match;
    bool ok = xQueueSend(queue, event, pdMS_TO_TICKS(100)) == pdTRUE;
    heap_caps_free(event);
    return ok;
}

// ---- NimBLE host task: only passes things on.

static int on_write(uint16_t from, uint16_t attr, struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    static event_t event;           // the host task is the only caller
    (void)attr, (void)arg;
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;
    event.kind = EV_FRAME;
    event.conn = from;
    if (ble_hs_mbuf_to_flat(ctxt->om, event.data, sizeof(event.data), &event.length))
        return BLE_ATT_ERR_INVALID_ATTR_VALUE_LEN;
    bool ok = xQueueSend(queue, &event, 0) == pdTRUE;
    memset(event.data, 0, sizeof(event.data));
    return ok ? 0 : BLE_ATT_ERR_INSUFFICIENT_RES;
}

static const struct ble_gatt_svc_def services[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &service_uuid.u,
        .characteristics = (struct ble_gatt_chr_def[]){
            {.uuid = &rx_uuid.u, .access_cb = on_write, .flags = BLE_GATT_CHR_F_WRITE},
            {.uuid = &tx_uuid.u, .access_cb = on_write, .flags = BLE_GATT_CHR_F_NOTIFY, .val_handle = &tx_handle},
            {0},
        },
    },
    {0},
};

static int on_gap(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        post(event->connect.status ? EV_DISCONNECT : EV_CONNECT, event->connect.conn_handle, 0, false);
        break;
    case BLE_GAP_EVENT_DISCONNECT:
        post(EV_DISCONNECT, event->disconnect.conn.conn_handle, 0, false);
        break;
    case BLE_GAP_EVENT_MTU:
        post(EV_MTU, event->mtu.conn_handle, event->mtu.value, false);
        break;
    default:
        break;
    }
    return 0;
}

static void on_sync(void)
{
    if (ble_hs_util_ensure_addr(0) || ble_hs_id_infer_auto(0, &own_addr_type)) ESP_LOGE(TAG, "No Bluetooth address");
    else post(EV_SYNC, 0, 0, false);
}

static void host_task(void *arg)
{
    (void)arg;
    nimble_port_run();
    nimble_port_freertos_deinit();
}

// ---- Setup task: owns the channel, the edited settings and the radio state.

static void advertise(void)
{
    if (!open_ || !synced || conn != BLE_HS_CONN_HANDLE_NONE || ble_gap_adv_active()) return;
    struct ble_hs_adv_fields adv = {
        .flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP,
        .uuids128 = &service_uuid,
        .num_uuids128 = 1,
        .uuids128_is_complete = 1,
    };
    struct ble_hs_adv_fields scan = {
        .name = (const uint8_t *)status.name,
        .name_len = (uint8_t)strlen(status.name),
        .name_is_complete = 1,
    };
    struct ble_gap_adv_params params = {.conn_mode = BLE_GAP_CONN_MODE_UND, .disc_mode = BLE_GAP_DISC_MODE_GEN};
    int rc = ble_gap_adv_set_fields(&adv);
    if (!rc) rc = ble_gap_adv_rsp_set_fields(&scan);
    if (!rc) rc = ble_gap_adv_start(own_addr_type, NULL, BLE_HS_FOREVER, &params, on_gap, NULL);
    if (rc) ESP_LOGE(TAG, "Advertising did not start (%d)", rc);
    set_stage(rc ? BLE_FAILED : BLE_WAITING, 0);
}

static void drop(void)
{
    if (conn != BLE_HS_CONN_HANDLE_NONE) ble_gap_terminate(conn, BLE_ERR_REM_USER_CONN_TERM);
}

static void random_bytes(void *context, uint8_t *out, size_t length)
{
    (void)context;
    esp_fill_random(out, length);       // true random: the radio is running
}

static bool send_frame(void *context, const uint8_t *frame, size_t length)
{
    (void)context;
    // Notifications share a small buffer pool with the radio. Wait for room.
    for (int tries = 0; tries < 200 && conn != BLE_HS_CONN_HANDLE_NONE; tries++) {
        struct os_mbuf *om = ble_hs_mbuf_from_flat(frame, (uint16_t)length);
        int rc = om ? ble_gatts_notify_custom(conn, tx_handle, om) : BLE_HS_ENOMEM;
        if (!rc) return true;
        if (rc != BLE_HS_ENOMEM && rc != BLE_HS_EBUSY) return false;
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return false;
}

static void show_code(void *context, uint32_t code)
{
    (void)context;
    set_stage(BLE_COMPARE, code);
}

static void on_message(void *context, const char *text, size_t length)
{
    (void)context;
    deadline = xTaskGetTickCount() + pdMS_TO_TICKS(IDLE_MS);
    setup_handle(&io, &edited, text, length);
}

static void send_json(void *context, const char *json)
{
    (void)context;
    if (!link_send(channel, json)) ESP_LOGW(TAG, "The page did not get an answer");
}

static int scan(void *context, setup_network_t *list, int max)
{
    (void)context;
    return net_scan(list, max);
}

static bool save(void *context, const config_t *config)
{
    (void)context;
    if (!store_save(config)) return false;
    portENTER_CRITICAL(&mux);
    status.changed = true;
    portEXIT_CRITICAL(&mux);
    return true;
}

static bool erase(void *context)
{
    (void)context;
    if (!store_erase()) return false;
    portENTER_CRITICAL(&mux);
    status.changed = true;
    portEXIT_CRITICAL(&mux);
    return true;
}

static void test(void *context, const config_t *config, char *code, size_t size)
{
    (void)context;
    set_stage(BLE_TESTING, 0);
    net_join(config->ssid, config->password);
    if (net_wait(WIFI_MS)) {
        net_clock_wait(8000);           // carries on with the build date if NTP is blocked
        verify_key(config->key, config->model, code, size);
    } else {
        snprintf(code, size, "wifi");
    }
    set_stage(BLE_TRUSTED, 0);
}

static void restart(void *context)
{
    (void)context;
    vTaskDelay(pdMS_TO_TICKS(600));     // let the answer out
    esp_restart();
}

static bool start_bluetooth(void)
{
    if (nimble_port_init() != ESP_OK) return false;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.sm_bonding = 0;          // link.c does the pairing, see link.h
    ble_svc_gap_init();
    ble_svc_gatt_init();
    if (ble_gatts_count_cfg(services) || ble_gatts_add_svcs(services)) return false;
    ble_svc_gap_device_name_set(status.name);
    nimble_port_freertos_init(host_task);
    return true;
}

static void handle(const event_t *event)
{
    bool ours = event->conn == conn;
    switch (event->kind) {
    case EV_SYNC:
        synced = true;
        break;
    case EV_OPEN:
        open_ = true;
        break;
    case EV_SHUT:
        open_ = false;
        if (ble_gap_adv_active()) ble_gap_adv_stop();
        drop();
        if (conn == BLE_HS_CONN_HANDLE_NONE) set_stage(BLE_OFF, 0);
        break;
    case EV_CONNECT:
        if (!open_) {
            ble_gap_terminate(event->conn, BLE_ERR_REM_USER_CONN_TERM);
            break;
        }
        conn = event->conn;
        link_reset(channel);
        deadline = xTaskGetTickCount() + pdMS_TO_TICKS(PAIR_MS);
        set_stage(BLE_PAIRING, 0);
        break;
    case EV_DISCONNECT:
        if (conn != BLE_HS_CONN_HANDLE_NONE && !ours) break;
        conn = BLE_HS_CONN_HANDLE_NONE;
        link_reset(channel);
        set_stage(open_ ? BLE_STARTING : BLE_OFF, 0);
        break;
    case EV_MTU:
        if (ours) link_set_frame(channel, event->value - 3);
        break;
    case EV_FRAME:
        if (ours && !link_receive(channel, event->data, event->length)) {
            ESP_LOGW(TAG, "The page broke the protocol, disconnecting");
            drop();
        }
        break;
    case EV_ANSWER:
        // The code guards against a tap meant for an earlier connection.
        if (status.stage != BLE_COMPARE || event->value != status.code) break;
        if (event->match && link_accept(channel)) {
            deadline = xTaskGetTickCount() + pdMS_TO_TICKS(IDLE_MS);
            set_stage(BLE_TRUSTED, 0);
            setup_greet(&io);
        } else {
            drop();
        }
        break;
    }
}

static void task(void *arg)
{
    static event_t event;
    (void)arg;
    if (!start_bluetooth()) {
        ESP_LOGE(TAG, "Bluetooth did not start");
        set_stage(BLE_FAILED, 0);
        vTaskDelete(NULL);
    }
    for (;;) {
        if (xQueueReceive(queue, &event, pdMS_TO_TICKS(1000)) == pdTRUE) {
            handle(&event);
            memset(event.data, 0, sizeof(event.data));
        }
        if (conn != BLE_HS_CONN_HANDLE_NONE && (int32_t)(xTaskGetTickCount() - deadline) > 0) {
            ESP_LOGI(TAG, "No activity, disconnecting");
            deadline = xTaskGetTickCount() + pdMS_TO_TICKS(5000);
            drop();
        }
        advertise();
    }
}

void ble_open(const config_t *config)
{
    if (!queue) {
        uint8_t mac[6] = {0};
        esp_efuse_mac_get_default(mac);
        snprintf(status.name, sizeof(status.name), "P4-Live-%02X%02X", mac[4], mac[5]);
        edited = *config;
        io = (setup_io_t){
            .send = send_json, .scan = scan, .save = save, .erase = erase, .test = test, .restart = restart,
        };
        const link_io_t link_io = {
            .random = random_bytes, .send = send_frame, .code = show_code, .message = on_message,
        };
        channel = link_create(&link_io);
        queue = xQueueCreateWithCaps(QUEUE, sizeof(event_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        set_stage(BLE_STARTING, 0);
        // Flash writes need the stack in internal RAM.
        if (!channel || !queue || xTaskCreate(task, "setup", 12 * 1024, NULL, 5, NULL) != pdPASS) {
            set_stage(BLE_FAILED, 0);
            return;
        }
    }
    set_stage(status.stage == BLE_OFF ? BLE_STARTING : status.stage, 0);
    post(EV_OPEN, 0, 0, false);
}

void ble_shut(void)
{
    if (queue) post(EV_SHUT, 0, 0, false);
}

void ble_answer(uint32_t code, bool match)
{
    post(EV_ANSWER, 0, code, match);
}

void ble_status(ble_status_t *out)
{
    portENTER_CRITICAL(&mux);
    *out = status;
    portEXIT_CRITICAL(&mux);
}
