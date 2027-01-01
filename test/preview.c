// Headless LVGL test. main/ui.c is the real one, this file plays main.c:
// it fills view_t, records the app_ calls and writes the pictures in docs/.
#include "ui.h"
#include "lvgl.h"

// In LVGL's private headers.
extern uint32_t (*const lv_text_encoded_next)(const char *text, uint32_t *at);

#include <math.h>
#include <png.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t pixels[SCREEN_WIDTH * SCREEN_HEIGHT] __attribute__((aligned(64)));
static view_t view = {.volume = 70, .wireless = true, .name = "P4-Live-3A7C"};
static lv_point_t pointer;
static bool pressed;
static unsigned frames;
static int calls, mutes, cameras, volume_moves, volume_done, answers;
static uint32_t answer_code;
static bool answer_match;

static void check(bool ok, const char *why)
{
    if (ok) return;
    fprintf(stderr, "Preview failed: %s\n", why);
    exit(EXIT_FAILURE);
}

void app_call(void) { calls++; }
void app_mute(void) { mutes++; view.muted = !view.muted; }
void app_camera(void) { cameras++; view.camera_on = !view.camera_on; }
void app_setup(bool open) { view.setup = open; }

void app_volume(int percent, bool done)
{
    view.volume = percent;
    volume_moves++;
    volume_done += done;
}

void app_answer(uint32_t code, bool match)
{
    answers++;
    answer_code = code;
    answer_match = match;
}

static void flush(lv_display_t *display, const lv_area_t *area, uint8_t *buffer)
{
    (void)area, (void)buffer;
    ++frames;
    lv_display_flush_ready(display);
}

static void input(lv_indev_t *dev, lv_indev_data_t *data)
{
    (void)dev;
    data->point = pointer;
    data->state = pressed ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

static void advance(int ms)
{
    for (int i = 0; i < ms; i += 10) {
        if (i % 50 == 0) ui_update(&view);
        lv_tick_inc(10);
        lv_timer_handler();
    }
}

static lv_obj_t *find_in(lv_obj_t *obj, const char *text)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return NULL;
    if (lv_obj_check_type(obj, &lv_label_class) && !strcmp(lv_label_get_text(obj), text)) return obj;
    for (uint32_t i = lv_obj_get_child_count(obj); i-- > 0;) {      // topmost first
        lv_obj_t *match = find_in(lv_obj_get_child(obj, (int32_t)i), text);
        if (match) return match;
    }
    return NULL;
}

static bool visible(const char *text)
{
    return find_in(lv_screen_active(), text) != NULL;
}

// Every visible label has to fit the screen and its font needs every glyph.
static void inspect(lv_obj_t *obj)
{
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return;
    if (lv_obj_check_type(obj, &lv_label_class)) {
        const char *text = lv_label_get_text(obj);
        const lv_font_t *font = lv_obj_get_style_text_font(obj, 0);
        lv_area_t a;
        lv_obj_get_coords(obj, &a);
        if (a.x1 < 0 || a.x2 >= SCREEN_WIDTH) check(false, text);
        uint32_t at = 0, letter;
        while ((letter = lv_text_encoded_next(text, &at)) != 0) {
            lv_font_glyph_dsc_t glyph;
            if (letter >= 32 && !lv_font_get_glyph_dsc(font, &glyph, letter, 0)) {
                fprintf(stderr, "No glyph U+%04X in \"%s\"\n", (unsigned)letter, text);
                exit(EXIT_FAILURE);
            }
        }
    }
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) inspect(lv_obj_get_child(obj, (int32_t)i));
}

static void tap_at(int x, int y)
{
    pointer.x = x;
    pointer.y = y;
    pressed = true;
    advance(80);
    pressed = false;
    advance(260);
}

static void tap(const char *text)
{
    lv_obj_t *label = find_in(lv_screen_active(), text);
    check(label != NULL, text);
    lv_area_t a;
    lv_obj_get_coords(label, &a);
    tap_at((a.x1 + a.x2) / 2, (a.y1 + a.y2) / 2);
}

static void save(const char *path)
{
    static uint8_t rgb[SCREEN_WIDTH * SCREEN_HEIGHT * 3];
    static unsigned previous;
    inspect(lv_screen_active());
    lv_obj_invalidate(lv_screen_active());
    advance(40);
    check(frames > previous, "screen did not redraw");
    previous = frames;
    for (int i = 0; i < SCREEN_WIDTH * SCREEN_HEIGHT; ++i) {
        const uint16_t v = pixels[i];
        rgb[3 * i] = (uint8_t)((v >> 11) * 255 / 31);
        rgb[3 * i + 1] = (uint8_t)(((v >> 5) & 63) * 255 / 63);
        rgb[3 * i + 2] = (uint8_t)((v & 31) * 255 / 31);
    }
    png_image image = {.version = PNG_IMAGE_VERSION, .width = SCREEN_WIDTH, .height = SCREEN_HEIGHT,
                       .format = PNG_FORMAT_RGB};
    check(png_image_write_to_file(&image, path, 0, rgb, 0, NULL), image.message);
    png_image_free(&image);
    puts(path);
}

static void say(live_speaker_t speaker, const char *text)
{
    live_transcript_t *c = &view.captions;
    if (c->count == LIVE_TRANSCRIPT_BLOCKS) {
        memmove(c->blocks, c->blocks + 1, sizeof(c->blocks[0]) * (LIVE_TRANSCRIPT_BLOCKS - 1));
        c->count--;
    }
    live_transcript_block_t *b = &c->blocks[c->count++];
    b->speaker = speaker;
    snprintf(b->text, sizeof(b->text), "%s", text);
    c->revision++;
}

// A drawn scene in place of a camera picture: a plant on a windowsill.
static const uint16_t *scene(void)
{
    enum { W = 132, H = 240 };
    static uint16_t art[W * H];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            int r = 168 + y / 8, g = 200 + y / 12, b = 222;                         // sky
            if (x % 66 < 4 || y < 6) { r = 236; g = 232; b = 224; }                 // window frame
            if (y > 196) { r = 176; g = 132; b = 92; }                              // sill
            for (int i = -3; i <= 3; i++) {                                         // leaves
                double t = (168.0 - y) / 110.0, middle = 66 + i * 15 * t * (1.3 - 0.4 * t);
                double width = 7.5 * sin(t * 3.1);
                if (t > 0 && t < 1 && fabs(x - middle) < width) { r = 46 + 9 * abs(i); g = 128 + 8 * i; b = 70; }
            }
            if (y >= 164 && y < 206 && abs(x - 66) < 30 - (y - 164) / 5) { r = 196; g = 98; b = 62; }   // pot
            art[y * W + x] = (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
        }
    }
    return art;
}

int main(int argc, char **argv)
{
    (void)argc, (void)argv;
    lv_init();
    lv_display_t *display = lv_display_create(SCREEN_WIDTH, SCREEN_HEIGHT);
    lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(display, pixels, NULL, sizeof(pixels), LV_DISPLAY_RENDER_MODE_FULL);
    lv_display_set_flush_cb(display, flush);
    lv_indev_t *dev = lv_indev_create();
    lv_indev_set_type(dev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(dev, input);
    ui_create(&view);
    advance(200);

    // First boot: nothing configured, the setup screen is open.
    check(visible("还没有配置") && visible("未联网"), "first boot");
    view.setup = true;
    advance(100);
    check(visible("正在打开蓝牙…"), "Bluetooth starting");
    view.stage = SETUP_WAITING;
    advance(100);
    check(visible("等待网页连接") && visible("P4-Live-3A7C") && !visible("一样"), "waiting");
    tap_at(240, 782 - 80);                      // empty space: nothing below reacts
    check(!calls && view.setup, "setup screen covers the buttons");
    save("docs/setup.png");
    view.stage = SETUP_PAIRING;
    advance(100);
    check(visible("正在建立加密连接…"), "pairing");
    view.stage = SETUP_COMPARE;
    view.code = 7342;                           // leading zeros matter
    advance(100);
    check(visible("007 342") && !visible("等待网页连接"), "code");
    save("docs/compare.png");
    tap("不一样");
    check(answers == 1 && !answer_match && answer_code == 7342, "different");
    tap("一样");
    check(answers == 2 && answer_match && answer_code == 7342, "same");
    view.stage = SETUP_TRUSTED;
    advance(100);
    check(visible("已连接，请在网页上填写") && visible("关闭"), "trusted");
    view.stage = SETUP_TESTING;
    advance(100);
    check(visible("正在测试 Wi-Fi 和 API Key…"), "testing");
    view.stage = SETUP_FAILED;
    advance(100);
    check(visible("蓝牙没有启动，请重新上电"), "failed");
    view.stage = SETUP_TRUSTED;
    view.changed = true;
    advance(100);
    check(visible("已保存，点“完成”重启后生效"), "saved");
    tap("完成");
    check(!view.setup && visible("还没有配置"), "setup closes");

    // Ready
    view.changed = false;
    view.configured = true;
    snprintf(view.ssid, sizeof(view.ssid), "HomeNet-5G");
    advance(100);
    check(visible("正在连接 Wi-Fi"), "joining");
    view.online = true;
    advance(100);
    check(visible("准备好了") && visible("HomeNet-5G") && !visible("摄像头"), "ready");
    tap("开始");
    check(calls == 1, "start");

    view.call = CALL_CONNECTING;
    advance(100);
    check(visible("正在接通") && visible("结束"), "connecting");
    view.call = CALL_LISTENING;
    view.seconds = 7;
    view.heard = 9000;
    say(LIVE_SPEAKER_USER, "明天去爬山，需要带伞吗？");
    advance(400);
    check(visible("请说") && visible("0:07"), "listening");
    view.call = CALL_SPEAKING;
    view.seconds = 12;
    view.played = 14000;
    say(LIVE_SPEAKER_ASSISTANT, "我查一下明天的天气。明天白天多云，傍晚可能有小雨，带一把轻便的折叠伞比较稳妥。");
    say(LIVE_SPEAKER_USER, "好，声音小一点");
    say(LIVE_SPEAKER_ASSISTANT, "好的，音量已经调到 50%。");
    advance(400);
    check(visible("正在回答") && visible("好，声音小一点"), "speaking");
    save("docs/talking.png");

    tap("静音");
    check(mutes == 1 && visible("麦克风已关") && visible("已静音"), "mute");
    tap("已静音");
    view.call = CALL_STANDBY;
    view.played = view.heard = 0;
    advance(300);
    check(visible("待机中") && visible("说话就会继续"), "standby");
    tap("结束");
    check(calls == 2, "end");
    view.call = CALL_ENDING;
    advance(100);
    check(visible("正在结束"), "ending");

    // Camera
    view.call = CALL_SPEAKING;
    view.camera_available = true;
    advance(100);
    tap("摄像头");
    check(cameras == 1 && view.camera_on, "camera on");
    view.picture = scene();
    view.picture_width = 132;
    view.picture_height = 240;
    view.picture_number = 1;
    view.seconds = 48;
    view.played = 11000;
    memset(&view.captions, 0, sizeof(view.captions));
    view.captions.revision = 100;
    say(LIVE_SPEAKER_USER, "你看看我这盆植物，叶子为什么发黄？");
    say(LIVE_SPEAKER_ASSISTANT, "从画面看是一盆虎尾兰，放在窗台上。底部的叶子偏黄，多半是浇水太勤。等土完全干透再浇，"
                                "冬天一个月一次就够了。");
    advance(400);
    save("docs/camera.png");
    for (int i = 0; i < 12; i++) say(i % 2 ? LIVE_SPEAKER_ASSISTANT : LIVE_SPEAKER_USER, i % 2 ? "嗯。" : "最后一句在最下面");
    advance(200);
    lv_obj_t *last = find_in(lv_screen_active(), "嗯。");
    lv_area_t a;
    lv_obj_get_coords(last, &a);
    check(a.y2 < 738 && a.y1 > 600, "captions scroll to the newest line");

    // Volume
    tap_at(368, 36);
    check(find_in(lv_screen_active(), LV_SYMBOL_VOLUME_MID) != NULL, "volume panel");
    tap_at(40 + 84 + 150, 114);
    check(volume_moves > 0 && volume_done == 1 && abs(view.volume - 50) <= 2, "volume");
    tap_at(368, 36);
    check(!visible(LV_SYMBOL_VOLUME_MID), "volume panel closes");

    // Errors, in both languages
    static const char *const errors[] = {
        "Live request failed (HTTP 401)", "Live request failed (HTTP 429)", "Live request failed (HTTP 0)",
        "Check Live model access", "Session startup timed out", "WebRTC disconnected", "Opus decode failed",
    };
    view.call = CALL_IDLE;
    view.camera_available = view.camera_on = false;
    for (int english = 0; english < 2; english++) {
        view.english = english;
        for (size_t i = 0; i < sizeof(errors) / sizeof(*errors); i++) {
            snprintf(view.error, sizeof(view.error), "%s", errors[i]);
            advance(60);
            inspect(lv_screen_active());
        }
        check(visible(english ? "Call failed: Opus decode failed" : "通话失败：Opus decode failed"), "unknown error");
    }
    // The gear opens setup again. English needs its own start, like a reboot.
    lv_obj_clean(lv_screen_active());
    view.error[0] = '\0';
    view.stage = SETUP_WAITING;
    ui_create(&view);
    advance(200);
    check(visible("Ready") && visible("Start"), "English");
    tap_at(436, 36);
    check(view.setup && visible("Bluetooth setup") && visible("Waiting for the page"), "English setup");
    save("docs/setup-en.png");
    view.stage = SETUP_COMPARE;
    advance(100);
    inspect(lv_screen_active());
    check(visible("Same") && visible("Different"), "English compare");
    printf("screens: %u frames\n", frames);
    return 0;
}
