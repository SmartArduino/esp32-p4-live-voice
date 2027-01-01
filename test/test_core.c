// Settings, setup commands and the resampler.
#include "config.h"
#include "resample.h"
#include "setup.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int checks;

static void check_(bool ok, const char *what, int line)
{
    checks++;
    if (ok) return;
    fprintf(stderr, "test_core.c:%d: %s\n", line, what);
    exit(1);
}
#define check(x) check_((x), #x, __LINE__)

#define KEY "sk-proj-0123456789abcdefWXYZ"

static const char *apply(config_t *c, const char *text)
{
    cJSON *json = cJSON_Parse(text);
    const char *bad = config_apply(c, json);
    cJSON_Delete(json);
    return bad ? bad : "";
}

static void test_config(void)
{
    config_t c, before;
    config_defaults(&c);
    check(!config_complete(&c) && !strcmp(c.model, DEFAULT_MODEL) && c.echo && !c.camera);
    check(!*apply(&c, "{\"ssid\":\"Home\",\"password\":\"12345678\",\"key\":\"" KEY "\",\"volume\":40,\"camera\":true}"));
    check(config_complete(&c) && c.volume == 40 && c.camera && c.rotate == 90);
    before = c;

    // A rejected change leaves everything as it was.
    static const struct { const char *json, *field; } bad[] = {
        {"[]", "cfg"}, {"null", "cfg"}, {"{\"ssid\":5}", "ssid"},
        {"{\"ssid\":\"123456789012345678901234567890123\"}", "ssid"},
        {"{\"password\":\"1234567\"}", "password"},
        {"{\"password\":\"zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz\"}", "password"},
        {"{\"key\":\"short\"}", "key"}, {"{\"key\":\"sk-0123456789abcdef with space\"}", "key"},
        {"{\"key\":\"sk-0123456789abcdef\\r\\nX-Evil: 1\"}", "key"}, {"{\"key\":\"sk-0123456789abcdef密钥\"}", "key"},
        {"{\"model\":\"\"}", "model"}, {"{\"model\":\"a b\"}", "model"}, {"{\"backend\":\"\"}", "backend"},
        {"{\"voice\":\"\"}", "voice"}, {"{\"lang\":\"fr\"}", "lang"}, {"{\"lang\":\"english\"}", "lang"},
        {"{\"volume\":101}", "volume"}, {"{\"volume\":-1}", "volume"}, {"{\"volume\":1.5}", "volume"},
        {"{\"volume\":\"5\"}", "volume"}, {"{\"rotate\":45}", "rotate"}, {"{\"rotate\":360}", "rotate"},
        {"{\"search\":1}", "search"}, {"{\"volume\":10,\"echo\":\"yes\"}", "echo"},
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
        const char *field = apply(&c, bad[i].json);
        if (strcmp(field, bad[i].field)) fprintf(stderr, "%s → \"%s\"\n", bad[i].json, field);
        check(!strcmp(field, bad[i].field));
        check(!memcmp(&c, &before, sizeof(c)));
    }
    check(!*apply(&c, "{\"password\":\"\"}"));          // open network
    check(!*apply(&c, "{\"password\":\"0123456789abcdef0123456789abcdef0123456789abcdef0123456789ABCDEF\"}"));
    check(!*apply(&c, "{\"prompt\":\"你是一个\\n\\\"管家\\\"\",\"greeting\":\"你好\",\"unknown\":1}"));

    // What the page sees has no secrets, what the flash gets restores everything.
    cJSON *seen = config_describe(&c);
    char *text = cJSON_PrintUnformatted(seen);
    check(!strstr(text, "sk-proj") && !strstr(text, "0123456789abcdef") && strstr(text, "\"key_hint\":\"WXYZ\""));
    cJSON_free(text);
    cJSON_Delete(seen);
    cJSON *stored = config_export(&c);
    config_t again;
    config_defaults(&again);
    check(!config_apply(&again, stored) && !memcmp(&again, &c, sizeof(c)));
    cJSON_Delete(stored);
    check(!*apply(&c, "{\"key\":\"\"}") && !config_complete(&c));
}

// ---- Setup commands with a recorder in place of the hardware

static char answer[8192];
static int saves, restarts, tests;
static bool storage_works = true;

static void send(void *context, const char *json)
{
    (void)context;
    snprintf(answer, sizeof(answer), "%s", json);
}

static int scan(void *context, setup_network_t *list, int max)
{
    (void)context;
    for (int i = 0; i < max; i++) {
        memset(list[i].ssid, 'a' + i, SSID_MAX);        // the longest answer there can be
        list[i].rssi = -50 - i;
    }
    return max;
}

static bool save(void *context, const config_t *c)
{
    (void)context, (void)c;
    saves++;
    return storage_works;
}

static bool erase(void *context)
{
    (void)context;
    return storage_works;
}

static void test(void *context, const config_t *c, char *code, size_t size)
{
    (void)context, (void)c;
    tests++;
    snprintf(code, size, "ok");
}

static void restart(void *context)
{
    (void)context;
    restarts++;
}

static const setup_io_t io = {
    .send = send, .scan = scan, .save = save, .erase = erase, .test = test, .restart = restart,
};

static bool says(config_t *c, const char *request, const char *expected)
{
    answer[0] = 0;
    setup_handle(&io, c, request, strlen(request));
    if (strstr(answer, expected)) return true;
    fprintf(stderr, "%s → %s\n", request, answer);
    return false;
}

static void test_setup(void)
{
    config_t c;
    config_defaults(&c);
    setup_greet(&io);
    check(!strcmp(answer, "{\"event\":\"ready\"}"));
    check(says(&c, "{\"id\":1,\"cmd\":\"read\"}", "\"id\":1,\"ok\":true,\"config\":{\"ssid\":\"\""));
    check(says(&c, "{\"id\":2,\"cmd\":\"test\"}", "\"result\":\"no_wifi\"") && !tests);
    check(says(&c, "{\"id\":3,\"cmd\":\"save\",\"config\":{\"ssid\":\"Home\"}}", "\"ok\":true") && saves == 1);
    check(says(&c, "{\"id\":4,\"cmd\":\"test\"}", "\"result\":\"no_key\"") && !tests);
    check(says(&c, "{\"id\":5,\"cmd\":\"save\",\"config\":{\"key\":\"bad key\"}}", "\"ok\":false,\"error\":\"key\""));
    check(says(&c, "{\"id\":5,\"cmd\":\"save\"}", "\"error\":\"cfg\"") && saves == 1);
    storage_works = false;
    check(says(&c, "{\"id\":6,\"cmd\":\"save\",\"config\":{\"key\":\"" KEY "\"}}", "\"error\":\"storage\"") && !c.key[0]);
    storage_works = true;
    check(says(&c, "{\"id\":7,\"cmd\":\"save\",\"config\":{\"key\":\"" KEY "\"}}", "\"key_hint\":\"WXYZ\""));
    check(!strstr(answer, KEY) && config_complete(&c));
    check(says(&c, "{\"id\":8,\"cmd\":\"test\"}", "\"result\":\"ok\"") && tests == 1);
    check(says(&c, "{\"id\":9,\"cmd\":\"scan\"}", "\"networks\":[{\"ssid\":\"aaaa") && strlen(answer) < 2048);
    storage_works = false;
    check(says(&c, "{\"id\":10,\"cmd\":\"erase\"}", "\"error\":\"storage\"") && config_complete(&c));
    storage_works = true;
    check(says(&c, "{\"id\":10,\"cmd\":\"erase\"}", "\"has_key\":false") && !config_complete(&c));
    check(says(&c, "{\"id\":11,\"cmd\":\"restart\"}", "\"ok\":true") && restarts == 1);
    static const char *const junk[] = {"", "{", "[]", "5", "{\"cmd\":5}", "{\"id\":\"x\",\"cmd\":\"nope\"}", "{\"config\":5}"};
    for (size_t i = 0; i < sizeof(junk) / sizeof(junk[0]); i++) check(says(&c, junk[i], "\"error\":\"command\""));
}

// ---- Resampler

enum { N = 24000 };
static int16_t in[N], middle[N + 8], out[2 * N];

static int run(resample_t *r, const int16_t *from, int count, int16_t *to)
{
    // In blocks of changing size, as the audio code does.
    int written = 0;
    for (int at = 0, step = 1; at < count; at += step, step = step * 7 % 479 + 1) {
        if (step > count - at) step = count - at;
        written += resample_run(r, from + at, step, to + written);
    }
    return written;
}

static double tone(const int16_t *pcm, int count, double frequency, double rate)
{
    double re = 0, im = 0;
    for (int i = 0; i < count; i++) {
        re += pcm[i] * cos(2 * M_PI * frequency * i / rate);
        im += pcm[i] * sin(2 * M_PI * frequency * i / rate);
    }
    return 2 * sqrt(re * re + im * im) / count;
}

static double rms(const int16_t *pcm, int count)
{
    double sum = 0;
    for (int i = 0; i < count; i++) sum += (double)pcm[i] * pcm[i];
    return sqrt(sum / count);
}

static void fill(double frequency, double amplitude, double rate, int count)
{
    for (int i = 0; i < count; i++) in[i] = (int16_t)lrint(amplitude * sin(2 * M_PI * frequency * i / rate));
}

static void test_resample(void)
{
    resample_t down, up;
    // Speech frequencies survive the round trip at their level, and cleanly.
    static const double speech[] = {100, 440, 1000, 3000, 6000};
    for (size_t i = 0; i < 5; i++) {
        resample_init(&down, 2, 3);
        resample_init(&up, 3, 2);
        fill(speech[i], 10000, 24000, N);
        int a = run(&down, in, N, middle);
        check(abs(a - N * 2 / 3) <= 1);
        int b = run(&up, middle, a, out);
        check(abs(b - N) <= 3);
        double level = tone(middle + 1600, 12800, speech[i], 16000), back = tone(out + 2400, 19200, speech[i], 24000);
        double total = rms(out + 2400, 19200), noise = sqrt(fabs(total * total - back * back / 2));
        check(fabs(level - 10000) < 200 && fabs(back - 10000) < 300);
        check(noise < 10000 / sqrt(2) / 300);               // 50 dB
    }
    // What a 16 kHz signal cannot carry must not fold back into it.
    resample_init(&down, 2, 3);
    fill(10000, 10000, 24000, N);
    int a = run(&down, in, N, middle);
    check(rms(middle + 1600, a - 1600) < 20);
    // A full-scale square wave overshoots when filtered. It has to clip, not
    // wrap around. Looks at the samples away from the edges, 23.75 in late.
    resample_init(&down, 2, 3);
    for (int i = 0; i < N; i++) in[i] = i / 50 % 2 ? 32767 : -32768;
    a = run(&down, in, N, middle);
    int clipped = 0;
    for (int i = 100; i < a; i++) {
        double source = i * 1.5 - 23.75;
        int part = (int)source % 50;
        if (part < 2 || part > 47) continue;
        check((int)source / 50 % 2 ? middle[i] > 20000 : middle[i] < -20000);
        clipped += middle[i] == 32767;
    }
    check(clipped > 100);
    // 20 ms in, 20 ms out, from the first block on.
    resample_init(&down, 2, 3);
    for (int i = 0; i < 10; i++) check(resample_run(&down, in, 480, middle) == 320);
}

int main(void)
{
    test_config();
    test_setup();
    test_resample();
    printf("core: %d checks passed\n", checks);
    return 0;
}
