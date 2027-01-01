#include "audio.h"
#include "resample.h"

#include "esp_aec.h"
#include "esp_board_manager_includes.h"
#include "esp_check.h"
#include "esp_codec_dev.h"
#include "esp_heap_caps.h"
#include "esp_log.h"

#include <string.h>

enum {
    RATE = 24000,
    BLOCK = 480,                // 20 ms, what the SDK asks for at a time
    MIC_GAIN_DB = 30,
    FIFO = 2048,                // more than the largest AEC frame plus a block
};

static const char *TAG = "audio";
static esp_codec_dev_handle_t speaker, microphone;
static bool speaker_open, microphone_open, use_echo;
static volatile int volume = 70;
static volatile int heard_peak, played_peak;

// Echo cancellation. Only the SDK's microphone task touches this.
typedef struct {
    aec_handle_t *aec;
    int frame;                          // samples per aec_process() at 16 kHz
    int16_t *mic, *reference, *clean;   // one AEC frame each, 16-byte aligned
    resample_t mic_down, reference_down, up;
    int filled;
    int16_t ready[FIFO];                // finished 24 kHz samples
    int available;
} echo_t;
static echo_t *echo;

static esp_err_t start(const char *name, esp_codec_dev_handle_t *out)
{
    dev_audio_codec_handles_t *codec = NULL;
    ESP_RETURN_ON_ERROR(esp_board_device_init(name), TAG, "Init %s", name);
    ESP_RETURN_ON_ERROR(esp_board_device_get_handle(name, (void **)&codec), TAG, "Get %s", name);
    ESP_RETURN_ON_FALSE(codec && codec->codec_dev, ESP_ERR_INVALID_STATE, TAG, "Missing %s", name);
    *out = codec->codec_dev;
    return ESP_OK;
}

static bool echo_create(void)
{
    echo = heap_caps_calloc(1, sizeof(*echo), MALLOC_CAP_SPIRAM);
    if (!echo) return false;
    echo->aec = aec_create(16000, 4, 1, AEC_MODE_FD_HIGH_PERF);
    if (!echo->aec) echo->aec = aec_create(16000, 4, 1, AEC_MODE_VOIP_HIGH_PERF);
    if (echo->aec) {
        echo->frame = aec_get_chunksize(echo->aec);
        size_t bytes = (size_t)echo->frame * sizeof(int16_t);
        if (echo->frame > 0 && echo->frame <= 1024) {
            echo->mic = heap_caps_aligned_calloc(16, 1, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            echo->reference = heap_caps_aligned_calloc(16, 1, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
            echo->clean = heap_caps_aligned_calloc(16, 1, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        }
        if (echo->mic && echo->reference && echo->clean) return true;
        aec_destroy(echo->aec);
    }
    heap_caps_free(echo->mic);
    heap_caps_free(echo->reference);
    heap_caps_free(echo->clean);
    heap_caps_free(echo);
    echo = NULL;
    return false;
}

static void echo_restart(void)
{
    resample_init(&echo->mic_down, 2, 3);
    resample_init(&echo->reference_down, 2, 3);
    resample_init(&echo->up, 3, 2);
    echo->filled = echo->available = 0;
}

esp_err_t audio_init(bool want_echo, int percent)
{
    volume = percent;
    ESP_RETURN_ON_ERROR(start(ESP_BOARD_DEVICE_NAME_AUDIO_DAC, &speaker), TAG, "Speaker");
    ESP_RETURN_ON_ERROR(start(ESP_BOARD_DEVICE_NAME_AUDIO_ADC, &microphone), TAG, "Microphone");
    use_echo = want_echo && echo_create();
    if (want_echo && !use_echo) ESP_LOGW(TAG, "Echo cancellation did not start, continuing without it");
    ESP_LOGI(TAG, "24 kHz duplex, echo cancellation %s", use_echo ? "on" : "off");
    return ESP_OK;
}

void audio_volume(int percent)
{
    volume = percent < 0 ? 0 : percent > 100 ? 100 : percent;
    if (speaker_open) esp_codec_dev_set_out_vol(speaker, volume);
}

int audio_get_volume(void)
{
    return volume;
}

static int peak(const int16_t *pcm, size_t samples, int value)
{
    for (size_t i = 0; i < samples; i++) {
        int level = pcm[i] < 0 ? -(pcm[i] + 1) : pcm[i];
        if (level > value) value = level;
    }
    return value;
}

void audio_levels(int *heard, int *played)
{
    // Only drives the animation, so a lost update does not matter.
    *heard = heard_peak;
    *played = played_peak;
    heard_peak = played_peak = 0;
}

esp_err_t audio_open(void *context)
{
    if (!speaker || !microphone) return ESP_ERR_INVALID_STATE;
    // Two channels each way. On the way in, the second one is not a second
    // microphone: the ES8311 feeds back what its DAC is playing.
    esp_codec_dev_sample_info_t format = {
        .bits_per_sample = 16,
        .channel = 2,
        .channel_mask = 0x03,
        .sample_rate = RATE,
    };
    speaker_open = esp_codec_dev_open(speaker, &format) == ESP_CODEC_DEV_OK;
    microphone_open = speaker_open && esp_codec_dev_open(microphone, &format) == ESP_CODEC_DEV_OK;
    if (!microphone_open) {
        ESP_LOGE(TAG, "The codec did not open at 24 kHz");
        audio_close(context);
        return ESP_FAIL;
    }
    esp_codec_dev_set_out_vol(speaker, volume);
    esp_codec_dev_set_in_gain(microphone, MIC_GAIN_DB);
    if (use_echo) echo_restart();
    return ESP_OK;
}

void audio_close(void *context)
{
    (void)context;
    if (microphone_open) esp_codec_dev_close(microphone);
    if (speaker_open) esp_codec_dev_close(speaker);
    microphone_open = speaker_open = false;
}

static bool read_block(int16_t *stereo)
{
    return esp_codec_dev_read(microphone, stereo, BLOCK * 2 * sizeof(int16_t)) == ESP_CODEC_DEV_OK;
}

// One block from the codec through the canceller into echo->ready.
static bool echo_step(void)
{
    int16_t stereo[BLOCK * 2], mic[BLOCK], reference[BLOCK];
    if (!read_block(stereo)) return false;
    for (int i = 0; i < BLOCK; i++) {
        mic[i] = stereo[2 * i];
        reference[i] = stereo[2 * i + 1];
    }
    int16_t mic16[BLOCK], reference16[BLOCK];
    int count = resample_run(&echo->mic_down, mic, BLOCK, mic16);
    resample_run(&echo->reference_down, reference, BLOCK, reference16);
    for (int at = 0; at < count;) {
        int part = echo->frame - echo->filled;
        if (part > count - at) part = count - at;
        memcpy(echo->mic + echo->filled, mic16 + at, (size_t)part * sizeof(int16_t));
        memcpy(echo->reference + echo->filled, reference16 + at, (size_t)part * sizeof(int16_t));
        echo->filled += part;
        at += part;
        if (echo->filled < echo->frame) break;
        echo->filled = 0;
        if (echo->available + echo->frame * 3 / 2 + 2 > FIFO) return false;
        aec_process(echo->aec, echo->mic, echo->reference, echo->clean);
        echo->available += resample_run(&echo->up, echo->clean, echo->frame, echo->ready + echo->available);
    }
    return true;
}

esp_err_t audio_read(void *context, int16_t *pcm, size_t samples)
{
    (void)context;
    if (!microphone_open || samples > BLOCK) return ESP_ERR_INVALID_STATE;
    if (!use_echo) {
        int16_t stereo[BLOCK * 2];
        if (esp_codec_dev_read(microphone, stereo, (int)(samples * 2 * sizeof(int16_t))) != ESP_CODEC_DEV_OK)
            return ESP_FAIL;
        for (size_t i = 0; i < samples; i++) pcm[i] = stereo[2 * i];
        heard_peak = peak(pcm, samples, heard_peak);
        return ESP_OK;
    }
    while (echo->available < (int)samples) {
        if (!echo_step()) return ESP_FAIL;
    }
    memcpy(pcm, echo->ready, samples * sizeof(int16_t));
    heard_peak = peak(pcm, samples, heard_peak);
    echo->available -= (int)samples;
    memmove(echo->ready, echo->ready + samples, (size_t)echo->available * sizeof(int16_t));
    return ESP_OK;
}

esp_err_t audio_write(void *context, const int16_t *pcm, size_t samples)
{
    (void)context;
    if (!speaker_open) return ESP_ERR_INVALID_STATE;
    int16_t stereo[BLOCK * 2];
    played_peak = peak(pcm, samples, played_peak);
    while (samples) {
        size_t count = samples > BLOCK ? BLOCK : samples;
        for (size_t i = 0; i < count; i++) stereo[2 * i] = stereo[2 * i + 1] = pcm[i];
        if (esp_codec_dev_write(speaker, stereo, (int)(count * 2 * sizeof(int16_t))) != ESP_CODEC_DEV_OK)
            return ESP_FAIL;
        pcm += count;
        samples -= count;
    }
    return ESP_OK;
}
