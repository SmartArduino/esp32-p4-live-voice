// Voice and video calls with the OpenAI Live API on the ESPP4-A DevKit.
#include "audio.h"
#include "ble.h"
#include "board.h"
#include "camera.h"
#include "net.h"
#include "store.h"
#include "tools.h"
#include "ui.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "live.h"
#include "live_esp32.h"
#include "nvs_flash.h"

#include <stdio.h>
#include <string.h>

enum {
    TICK_MS = 50,
    STANDBY_S = 30,             // silence before the model is paused
    HANG_UP_MS = 3 * 60 * 1000, // silence before the call is ended: it costs money
    SPEAKING_MS = 500,
};

static const char *TAG = "main";
static config_t config;         // in use, fixed until the next restart
static bool live_ready, setup_open;
static view_t view;

static const char PROMPT[] =
    "You are a friendly voice assistant running on a small device with a 5-inch screen, a speaker and a microphone. "
    "Always reply in the language the user is speaking. Keep answers short and natural, as in a phone call. "
    "Delegate questions that need current information, calculation, longer thought or a device function to your "
    "backend and wait for its result before stating it.";
static const char CAMERA_PROMPT[] =
    " When the camera is on you receive about one picture per second from it. Use it when the user asks about "
    "something they show you, and say so if the picture is too dark or blurred to tell.";

// The SDK fixes the voice to "marin" and offers no setting. The linker routes
// its one call to live_session_create() through here (see CMakeLists.txt), so
// the SDK's sources stay untouched.
live_result_t __real_live_session_create(const live_config_t *settings, live_session_t **out);
live_result_t __wrap_live_session_create(const live_config_t *settings, live_session_t **out);

live_result_t __wrap_live_session_create(const live_config_t *settings, live_session_t **out)
{
    live_config_t mine = *settings;
    mine.voice = config.voice;
    return __real_live_session_create(&mine, out);
}

static esp_err_t start_live(void)
{
    static live_esp32_config_t live;
    static char prompt[PROMPT_MAX + sizeof(CAMERA_PROMPT)], backend[512];
    snprintf(prompt, sizeof(prompt), "%s%s", config.prompt[0] ? config.prompt : PROMPT,
             config.camera ? CAMERA_PROMPT : "");
    snprintf(backend, sizeof(backend), "%s%s Keep answers to one or two sentences, they are read aloud.",
             config.search ? "Use web search for questions that need current information. " : "", TOOLS_INSTRUCTIONS);
    live = (live_esp32_config_t){
        .api_key = config.key,
        .model = config.model,
        .responses_model = config.backend,
        .responses_instructions = backend,
        .responses_web_search = config.search,
        .instructions = prompt,
        .greeting = config.greeting[0] ? config.greeting : NULL,
        .audio_open = audio_open,
        .audio_close = audio_close,
        .read = audio_read,
        .write = audio_write,
        .tools_json = TOOLS_JSON,
        .execute_tool = tools_execute,
        // Standby costs less than listening. With a greeting the model has
        // to be awake from the start, so there is no standby then.
        .wake_on_speech = !config.greeting[0],
        .idle_timeout_s = config.greeting[0] ? 0 : STANDBY_S,
        .capture_video = config.camera ? camera_capture : NULL,
        .video_close = config.camera ? camera_close : NULL,
    };
    return live_esp32_init(&live);
}

// ---- Taps on the screen

void app_call(void)
{
    live_esp32_status_t *status = heap_caps_calloc(1, sizeof(*status), MALLOC_CAP_SPIRAM);
    if (!status) return;
    live_esp32_status(status);
    if (status->busy) live_esp32_stop();
    else if (!config_complete(&config)) app_setup(true);
    else if (live_ready && net_connected()) live_esp32_start();
    heap_caps_free(status);
}

void app_mute(void)
{
    if (view.call != CALL_IDLE) live_esp32_mute(!view.muted);
}

void app_camera(void)
{
    camera_switch(!camera_on());
}

void app_volume(int percent, bool done)
{
    audio_volume(percent);
    if (!done) return;
    // The stored settings may be newer than the ones in use.
    config_t *stored = heap_caps_malloc(sizeof(*stored), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!stored) return;
    store_load(stored);
    stored->volume = percent;
    store_save(stored);
    memset(stored, 0, sizeof(*stored));
    heap_caps_free(stored);
}

void app_setup(bool open)
{
    if (open) {
        live_esp32_stop();
        ble_open(&config);
    } else {
        if (view.changed) esp_restart();
        ble_shut();
    }
    setup_open = open;
}

void app_answer(uint32_t code, bool match)
{
    ble_answer(code, match);
}

// ---- Screen contents

static void look_at_call(int64_t now_ms)
{
    static live_esp32_status_t status;
    static bool was_busy;
    static int64_t started, last_sound, last_word;
    static uint32_t words;
    live_esp32_status(&status);
    audio_levels(&view.heard, &view.played);

    if (status.busy && !was_busy) {
        started = last_word = now_ms;
        view.error[0] = '\0';
    }
    // "Session ended" and the like are not errors.
    if (!status.busy && was_busy && strncmp(status.status, "Session ended", 13) &&
        strncmp(status.status, "Closed locally", 14) && strncmp(status.status, "Ending", 6))
        snprintf(view.error, sizeof(view.error), "%s", status.status);
    was_busy = status.busy;

    if (view.played > 300) last_sound = now_ms;
    if (status.transcript_revision != words || now_ms - last_sound < SPEAKING_MS) {
        words = status.transcript_revision;
        last_word = now_ms;
    }
    if (status.active && now_ms - last_word > HANG_UP_MS) {
        ESP_LOGI(TAG, "Nobody spoke for three minutes, ending the call");
        live_esp32_stop();
        last_word = now_ms;
    }

    view.muted = status.muted;
    view.seconds = status.busy ? (int)((now_ms - started) / 1000) : 0;
    view.call = !status.busy                            ? CALL_IDLE
                : !strncmp(status.status, "Ending", 6)  ? CALL_ENDING
                : !status.active                        ? CALL_CONNECTING
                : now_ms - last_sound < SPEAKING_MS     ? CALL_SPEAKING
                : status.standby                        ? CALL_STANDBY
                                                        : CALL_LISTENING;
    if (status.transcript_revision != view.captions.revision) live_esp32_transcripts(&view.captions);
}

static void look_at_setup(void)
{
    static const setup_stage_t stages[] = {
        [BLE_OFF] = SETUP_STARTING,     [BLE_STARTING] = SETUP_STARTING, [BLE_WAITING] = SETUP_WAITING,
        [BLE_PAIRING] = SETUP_PAIRING,  [BLE_COMPARE] = SETUP_COMPARE,   [BLE_TRUSTED] = SETUP_TRUSTED,
        [BLE_TESTING] = SETUP_TESTING,  [BLE_FAILED] = SETUP_FAILED,
    };
    ble_status_t ble;
    ble_status(&ble);
    view.setup = setup_open;
    view.stage = stages[ble.stage];
    view.code = ble.code;
    view.changed = ble.changed;
    snprintf(view.name, sizeof(view.name), "%s", ble.name);
}

static void look_at_rest(void)
{
    view.wireless = net_ready();
    view.online = net_connected();
    snprintf(view.ssid, sizeof(view.ssid), "%s", net_ssid());
    view.volume = audio_get_volume();
    view.camera_on = config.camera && camera_on();
}

static void look_at_camera(void)
{
    static uint16_t *picture;
    if (!config.camera) return;
    if (!picture) picture = heap_caps_calloc(PREVIEW_LONG * PREVIEW_SHORT, 2, MALLOC_CAP_SPIRAM);
    if (!picture) return;
    view.picture_number = camera_preview(view.picture_number, picture, &view.picture_width, &view.picture_height);
    view.picture = view.picture_number ? picture : NULL;
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    store_load(&config);
    ESP_ERROR_CHECK(board_init());

    view.english = !strcmp(config.lang, "en");
    view.configured = config_complete(&config);
    view.camera_available = config.camera;
    view.volume = config.volume;
    view.wireless = true;
    board_lock(0);
    ui_create(&view);
    board_unlock();

    if (audio_init(config.echo, config.volume) != ESP_OK) ESP_LOGE(TAG, "ES8311 not available");
    camera_init(config.rotate, config.camera);
    if (net_start()) {
        net_clock_init();
        if (config.ssid[0]) net_join(config.ssid, config.password);
    }
    if (view.configured) {
        err = start_live();
        live_ready = err == ESP_OK;
        if (live_ready) live_esp32_preconnect(true);    // opens TLS ahead of the call, costs nothing
        else snprintf(view.error, sizeof(view.error), "%s", esp_err_to_name(err));
    } else if (net_ready()) {
        app_setup(true);
    }
    ESP_LOGI(TAG, "Started, free heap %u, PSRAM %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(TICK_MS));
        // The same lock guards view: the callbacks above read it.
        if (!board_lock(200)) continue;
        look_at_call(esp_timer_get_time() / 1000);
        look_at_setup();
        look_at_rest();
        look_at_camera();
        ui_update(&view);
        board_unlock();
    }
}
