#include "ui.h"
#include "font_cn.h"

#include <stdio.h>
#include <string.h>

enum {
    INK = 0xF2F5FB, SOFT = 0x98A2B8, GROUND = 0x0A0E17, CARD = 0x171E2E, LINE = 0x28324A,
    BLUE = 0x4F7DF9, GREEN = 0x2FBF95, AMBER = 0xE0A03C, RED = 0xE5575B, GREY = 0x5B6680,
    CAPTIONS_W = 448, TEXT_MAX = 364, PAD = 12,
    ORB_Y = 200, ORB_BASE = 120, ORB_SWING = 90,
};

static view_t now;                      // what the screen shows
static lv_obj_t *wifi_icon, *wifi_name, *state, *hint, *captions, *rows[LIVE_TRANSCRIPT_BLOCKS],
    *texts[LIVE_TRANSCRIPT_BLOCKS], *rings[3], *picture, *volume_panel, *volume_slider;
static lv_obj_t *mute_button, *mute_icon, *call_button, *call_text, *camera_button, *camera_icon;
static lv_obj_t *setup, *setup_wait, *setup_compare, *setup_state, *setup_name, *setup_code, *setup_steps, *setup_close;
static lv_image_dsc_t picture_image;
static float level;
static uint32_t captions_revision;

static const char *T(const char *chinese, const char *english)
{
    return now.english ? english : chinese;
}

static void show(lv_obj_t *obj, bool visible)
{
    if (visible) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static void set_text(lv_obj_t *label, const char *text)
{
    if (strcmp(lv_label_get_text(label), text)) lv_label_set_text(label, text);
}

static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, int radius)
{
    lv_obj_t *obj = lv_obj_create(parent);
    lv_obj_remove_style_all(obj);
    lv_obj_set_pos(obj, x, y);
    lv_obj_set_size(obj, w, h);
    lv_obj_set_style_bg_color(obj, lv_color_hex(color), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(obj, radius, 0);
    lv_obj_remove_flag(obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return obj;
}

static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, const char *text)
{
    lv_obj_t *obj = lv_label_create(parent);
    lv_obj_set_style_text_font(obj, font, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
    lv_label_set_text(obj, text);
    return obj;
}

static lv_obj_t *wide_label(lv_obj_t *parent, const lv_font_t *font, uint32_t color, int y, int w)
{
    lv_obj_t *obj = label(parent, font, color, "");
    lv_obj_set_width(obj, w);
    lv_obj_align(obj, LV_ALIGN_TOP_MID, 0, y);
    lv_obj_set_style_text_align(obj, LV_TEXT_ALIGN_CENTER, 0);
    return obj;
}

static lv_obj_t *button(lv_obj_t *parent, int x, int y, int w, int h, uint32_t color, lv_event_cb_t cb, void *arg)
{
    lv_obj_t *obj = box(parent, x, y, w, h, color, h / 2);
    lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_opa(obj, LV_OPA_70, LV_STATE_PRESSED);
    lv_obj_add_event_cb(obj, cb, LV_EVENT_CLICKED, arg);
    return obj;
}

static lv_obj_t *centered(lv_obj_t *parent, const lv_font_t *font, const char *text)
{
    lv_obj_t *obj = label(parent, font, INK, text);
    lv_obj_center(obj);
    return obj;
}

// ---- Taps

static void on_call(lv_event_t *e)
{
    (void)e;
    app_call();
}

static void on_mute(lv_event_t *e)
{
    (void)e;
    app_mute();
}

static void on_camera(lv_event_t *e)
{
    (void)e;
    app_camera();
}

static void on_gear(lv_event_t *e)
{
    (void)e;
    show(volume_panel, false);
    app_setup(true);
}

static void on_close(lv_event_t *e)
{
    (void)e;
    app_setup(false);
}

static void on_speaker(lv_event_t *e)
{
    (void)e;
    show(volume_panel, lv_obj_has_flag(volume_panel, LV_OBJ_FLAG_HIDDEN));
}

static void on_slider(lv_event_t *e)
{
    app_volume(lv_slider_get_value(volume_slider), lv_event_get_code(e) == LV_EVENT_RELEASED);
}

static void on_answer(lv_event_t *e)
{
    app_answer(now.code, lv_event_get_user_data(e) != NULL);
}

// ---- Talk screen

static uint32_t orb_color(void)
{
    if (now.call == CALL_IDLE) return now.online && now.configured ? BLUE : GREY;
    if (now.call == CALL_CONNECTING || now.call == CALL_ENDING) return AMBER;
    if (now.muted) return RED;
    if (now.call == CALL_STANDBY) return GREY;
    return now.call == CALL_SPEAKING ? GREEN : BLUE;
}

static void animate(lv_timer_t *timer)
{
    (void)timer;
    int peak = now.call == CALL_SPEAKING ? now.played : now.call == CALL_LISTENING && !now.muted ? now.heard : 0;
    float target = (float)peak / 16000.0f;
    if (target > 1) target = 1;
    level += (target - level) * (target > level ? 0.5f : 0.15f);
    int center = now.picture && now.camera_on && now.call != CALL_IDLE ? (SCREEN_WIDTH - now.picture_width - 24) / 2
                                                                      : SCREEN_WIDTH / 2;
    for (int i = 0; i < 3; i++) {
        int size = ORB_BASE - 26 * i + (int)(level * (float)ORB_SWING * (1.0f - 0.3f * (float)i));
        if (lv_obj_get_width(rings[i]) == size && lv_obj_get_x(rings[i]) == center - size / 2) continue;
        lv_obj_set_size(rings[i], size, size);
        lv_obj_set_pos(rings[i], center - size / 2, ORB_Y - size / 2);
    }
}

static const char *explain(const char *error)
{
    static char text[200];
    static const struct { const char *from, *chinese, *english; } known[] = {
        {"HTTP 401", "API Key 无效，请重新配置", "The API key was refused. Set it again."},
        {"HTTP 403", "这个地区或这个 Key 不能使用该服务", "Not available for this key or region"},
        {"HTTP 429", "额度不足或请求过多", "Out of quota or too many requests"},
        {"HTTP 0", "连不上 OpenAI，请检查网络", "OpenAI cannot be reached. Check the network."},
        {"Check Live model access", "这个 Key 不能使用所选的语音模型", "This key has no access to the voice model"},
        {"timed out", "连接超时，请重试", "Timed out, please try again"},
        {"disconnected", "通话断开了", "The call was cut off"},
        {"data channel closed", "通话断开了", "The call was cut off"},
        {"Live API error", "服务返回错误，详见串口日志", "The service reported an error, see the USB log"},
        {"Audio is busy", "音频设备不可用", "The audio device is not available"},
    };
    for (size_t i = 0; i < sizeof(known) / sizeof(known[0]); i++) {
        if (strstr(error, known[i].from)) return T(known[i].chinese, known[i].english);
    }
    snprintf(text, sizeof(text), "%s%s", T("通话失败：", "Call failed: "), error);
    return text;
}

static void update_state(void)
{
    const char *title = "", *detail = "";
    char clock[16];
    snprintf(clock, sizeof(clock), "%d:%02d", now.seconds / 60, now.seconds % 60);
    switch (now.call) {
    case CALL_IDLE:
        if (!now.wireless) {
            title = T("无线模块没有启动", "No wireless module");
            detail = T("请重新上电", "Please power-cycle the board");
        } else if (!now.configured) {
            title = T("还没有配置", "Not set up yet");
            detail = T("点右上角的齿轮，用手机或电脑配置", "Tap the gear to set up from a phone or PC");
        } else if (!now.online) {
            title = T("正在连接 Wi-Fi", "Connecting to Wi-Fi");
            detail = now.ssid;
        } else if (now.error[0]) {
            title = T("通话没有成功", "That did not work");
            detail = explain(now.error);
        } else {
            title = T("准备好了", "Ready");
            detail = T("点“开始”，然后直接说话", "Tap Start, then just talk");
        }
        break;
    case CALL_CONNECTING:
        title = T("正在接通", "Connecting");
        break;
    case CALL_ENDING:
        title = T("正在结束", "Ending");
        break;
    case CALL_STANDBY:
        title = now.muted ? T("麦克风已关", "Microphone off") : T("待机中", "Standing by");
        detail = now.muted ? clock : T("说话就会继续", "Speak to continue");
        break;
    default:
        title = now.muted ? T("麦克风已关", "Microphone off")
                          : now.call == CALL_SPEAKING ? T("正在回答", "Speaking") : T("请说", "Listening");
        detail = clock;
    }
    set_text(state, title);
    set_text(hint, detail);

    uint32_t color = orb_color();
    for (int i = 0; i < 3; i++) lv_obj_set_style_bg_color(rings[i], lv_color_hex(color), 0);

    bool busy = now.call != CALL_IDLE;
    set_text(wifi_name, now.online ? now.ssid : T("未联网", "Offline"));
    lv_obj_set_style_text_color(wifi_icon, lv_color_hex(now.online ? GREEN : GREY), 0);
    set_text(call_text, busy ? T("结束", "End") : T("开始", "Start"));
    lv_obj_set_style_bg_color(call_button, lv_color_hex(busy ? RED : now.online && now.configured ? BLUE : LINE), 0);
    lv_obj_set_style_bg_color(mute_button, lv_color_hex(now.muted && busy ? RED : CARD), 0);
    lv_obj_set_style_text_color(mute_icon, lv_color_hex(busy ? INK : GREY), 0);
    set_text(mute_icon, now.muted && busy ? T("已静音", "Muted") : T("静音", "Mute"));
    show(camera_button, now.camera_available);
    lv_obj_set_width(call_button, now.camera_available ? 176 : 304);
    lv_obj_set_style_bg_color(camera_button, lv_color_hex(now.camera_on ? GREEN : CARD), 0);
    lv_obj_set_style_text_color(camera_icon, lv_color_hex(now.camera_on ? INK : SOFT), 0);
}

static void update_captions(void)
{
    const live_transcript_t *c = &now.captions;
    if (c->revision == captions_revision) return;
    captions_revision = c->revision;
    unsigned count = c->count > LIVE_TRANSCRIPT_BLOCKS ? LIVE_TRANSCRIPT_BLOCKS : c->count;
    for (unsigned i = 0; i < LIVE_TRANSCRIPT_BLOCKS; i++) {
        show(rows[i], i < count && c->blocks[i].text[0]);
        if (i >= count) continue;
        bool user = c->blocks[i].speaker == LIVE_SPEAKER_USER;
        set_text(texts[i], c->blocks[i].text);
        // As wide as the text, the user's on the right.
        lv_point_t size;
        lv_text_get_size(&size, c->blocks[i].text, &font_cn_20, 0, 0, TEXT_MAX, LV_TEXT_FLAG_NONE);
        int width = size.x + 2 > TEXT_MAX ? TEXT_MAX : size.x + 2;
        lv_obj_set_width(texts[i], width);
        lv_obj_set_width(rows[i], width + 2 * PAD);
        lv_obj_set_style_bg_color(rows[i], lv_color_hex(user ? 0x25408F : CARD), 0);
        lv_obj_set_style_margin_left(rows[i], user ? CAPTIONS_W - width - 2 * PAD : 0, 0);
    }
    lv_obj_update_layout(captions);
    lv_obj_scroll_to_y(captions, LV_COORD_MAX, LV_ANIM_OFF);
}

static void update_picture(uint32_t shown)
{
    bool visible = now.picture && now.camera_on && now.call != CALL_IDLE;
    show(picture, visible);
    if (!visible || shown == now.picture_number) return;
    picture_image = (lv_image_dsc_t){
        .header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_RGB565, .w = (uint32_t)now.picture_width,
                   .h = (uint32_t)now.picture_height, .stride = (uint32_t)now.picture_width * 2},
        .data_size = (uint32_t)(now.picture_width * now.picture_height * 2),
        .data = (const uint8_t *)now.picture,
    };
    lv_image_cache_drop(&picture_image);
    lv_image_set_src(picture, &picture_image);
    lv_obj_set_pos(picture, SCREEN_WIDTH - now.picture_width - 16, 80);
    lv_obj_invalidate(picture);
}

// ---- Setup screen

static void update_setup(void)
{
    show(setup, now.setup);
    if (!now.setup) return;
    bool compare = now.stage == SETUP_COMPARE;
    show(setup_wait, !compare);
    show(setup_compare, compare);
    if (compare) {
        char text[8];
        snprintf(text, sizeof(text), "%03u %03u", (unsigned)(now.code / 1000 % 1000), (unsigned)(now.code % 1000));
        set_text(setup_code, text);
    }
    set_text(setup_name, now.name);
    const char *text = "";
    uint32_t color = SOFT;
    switch (now.stage) {
    case SETUP_STARTING: text = T("正在打开蓝牙…", "Turning Bluetooth on…"); break;
    case SETUP_WAITING:
        text = now.changed ? T("已保存，点“完成”重启后生效", "Saved. Tap Done to restart and use it")
                           : T("等待网页连接", "Waiting for the page");
        break;
    case SETUP_PAIRING: text = T("正在建立加密连接…", "Setting up encryption…"); break;
    case SETUP_COMPARE: break;
    case SETUP_TRUSTED:
        text = now.changed ? T("已保存，点“完成”重启后生效", "Saved. Tap Done to restart and use it")
                           : T("已连接，请在网页上填写", "Connected, continue on the page");
        color = GREEN;
        break;
    case SETUP_TESTING: text = T("正在测试 Wi-Fi 和 API Key…", "Testing Wi-Fi and the API key…"); color = AMBER; break;
    case SETUP_FAILED: text = T("蓝牙没有启动，请重新上电", "Bluetooth did not start, power-cycle the board"); color = RED; break;
    }
    set_text(setup_state, text);
    lv_obj_set_style_text_color(setup_state, lv_color_hex(color), 0);
    set_text(setup_close, now.changed ? T("完成", "Done") : T("关闭", "Close"));
}

static void create_setup(lv_obj_t *screen)
{
    setup = box(screen, 0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, GROUND, 0);
    lv_obj_add_flag(setup, LV_OBJ_FLAG_CLICKABLE);          // keeps taps off the screen below
    lv_obj_t *title = wide_label(setup, &font_cn_28, INK, 32, 440);
    lv_label_set_text(title, T("蓝牙配置", "Bluetooth setup"));

    setup_wait = box(setup, 0, 84, SCREEN_WIDTH, 560, GROUND, 0);
    lv_obj_t *card = box(setup_wait, (SCREEN_WIDTH - 232) / 2, 0, 232, 232, 0xFFFFFF, 16);
    lv_obj_t *code = lv_qrcode_create(card);
    lv_qrcode_set_size(code, 200);
    lv_qrcode_set_dark_color(code, lv_color_hex(0x000000));
    lv_qrcode_set_light_color(code, lv_color_hex(0xFFFFFF));
    lv_qrcode_update(code, SETUP_URL, strlen(SETUP_URL));
    lv_obj_center(code);
    lv_obj_t *url = wide_label(setup_wait, &lv_font_montserrat_20, BLUE, 250, 460);
    lv_label_set_text(url, "dohome.doit.am/p4live");
    setup_steps = label(setup_wait, &font_cn_20, INK, T(
        "1  安卓手机用 Chrome 扫码，或在电脑上用\n    Chrome / Edge 打开上面的网址\n"
        "2  点“连接设备”，选择下面这个名字\n"
        "3  核对两边显示的六位数字，然后填写\n    Wi-Fi 和 API Key",
        "1  Scan with Chrome on Android, or open the\n    address in Chrome or Edge on a computer\n"
        "2  Press Connect and pick the name below\n"
        "3  Compare the six digits, then enter\n    Wi-Fi and API key"));
    lv_obj_set_pos(setup_steps, 32, 296);
    lv_obj_set_style_text_line_space(setup_steps, 8, 0);
    setup_name = wide_label(setup_wait, &lv_font_montserrat_28, INK, 474, 440);
    lv_obj_t *note = wide_label(setup_wait, &font_cn_20, GREY, 522, 440);
    lv_label_set_text(note, T("iPhone 的 Safari 不支持网页蓝牙", "Safari on iPhone has no Web Bluetooth"));

    setup_compare = box(setup, 0, 150, SCREEN_WIDTH, 420, GROUND, 0);
    lv_obj_t *ask = wide_label(setup_compare, &font_cn_28, INK, 0, 440);
    lv_label_set_text(ask, T("和网页上的数字一样吗？", "Same number on the page?"));
    lv_obj_t *frame = box(setup_compare, 60, 70, 360, 130, CARD, 20);
    setup_code = centered(frame, &lv_font_montserrat_48, "000 000");
    lv_obj_t *no = button(setup_compare, 40, 250, 190, 84, CARD, on_answer, NULL);
    centered(no, &font_cn_28, T("不一样", "Different"));
    lv_obj_t *yes = button(setup_compare, 250, 250, 190, 84, GREEN, on_answer, setup);
    centered(yes, &font_cn_28, T("一样", "Same"));
    lv_obj_t *why = wide_label(setup_compare, &font_cn_20, SOFT, 362, 440);
    lv_label_set_text(why, T("数字一样，才说明连的是你的网页", "Same digits mean it is your page"));

    setup_state = wide_label(setup, &font_cn_20, SOFT, 668, 440);
    lv_obj_t *close = button(setup, 120, 730, 240, 84, CARD, on_close, NULL);
    setup_close = centered(close, &font_cn_28, T("关闭", "Close"));
    show(setup, false);
}

void ui_create(const view_t *view)
{
    now = *view;
    lv_obj_t *screen = lv_screen_active();
    lv_obj_set_style_bg_color(screen, lv_color_hex(GROUND), 0);
    lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

    wifi_icon = label(screen, &lv_font_montserrat_28, GREY, LV_SYMBOL_WIFI);
    lv_obj_set_pos(wifi_icon, 20, 20);
    wifi_name = label(screen, &font_cn_20, SOFT, "");
    lv_label_set_long_mode(wifi_name, LV_LABEL_LONG_DOT);
    lv_obj_set_size(wifi_name, 250, 28);
    lv_obj_set_pos(wifi_name, 66, 22);
    lv_obj_t *speaker = button(screen, 340, 8, 56, 56, CARD, on_speaker, NULL);
    centered(speaker, &lv_font_montserrat_28, LV_SYMBOL_VOLUME_MAX);
    lv_obj_t *gear = button(screen, 408, 8, 56, 56, CARD, on_gear, NULL);
    centered(gear, &lv_font_montserrat_28, LV_SYMBOL_SETTINGS);

    static const lv_opa_t opacity[3] = {50, 110, LV_OPA_COVER};
    for (int i = 0; i < 3; i++) {
        rings[i] = box(screen, 0, 0, 10, 10, BLUE, LV_RADIUS_CIRCLE);
        lv_obj_set_style_bg_opa(rings[i], opacity[i], 0);
    }
    picture = lv_image_create(screen);
    lv_obj_set_style_radius(picture, 14, 0);
    lv_obj_set_style_clip_corner(picture, true, 0);
    show(picture, false);

    state = wide_label(screen, &font_cn_28, INK, 334, 440);
    hint = wide_label(screen, &font_cn_20, SOFT, 376, 440);

    captions = box(screen, 16, 424, CAPTIONS_W, 290, GROUND, 0);
    lv_obj_add_flag(captions, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_scroll_dir(captions, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(captions, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_flex_flow(captions, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(captions, 10, 0);
    for (int i = 0; i < LIVE_TRANSCRIPT_BLOCKS; i++) {
        rows[i] = box(captions, 0, 0, TEXT_MAX + 2 * PAD, LV_SIZE_CONTENT, CARD, 14);
        lv_obj_set_style_pad_all(rows[i], PAD, 0);
        texts[i] = label(rows[i], &font_cn_20, INK, "");
        lv_obj_set_width(texts[i], TEXT_MAX);
        show(rows[i], false);
    }

    mute_button = button(screen, 24, 738, 112, 88, CARD, on_mute, NULL);
    mute_icon = centered(mute_button, &font_cn_20, "");
    call_button = button(screen, 152, 738, 176, 88, BLUE, on_call, NULL);
    call_text = centered(call_button, &font_cn_28, "");
    camera_button = button(screen, 344, 738, 112, 88, CARD, on_camera, NULL);
    camera_icon = centered(camera_button, &font_cn_20, T("摄像头", "Camera"));

    volume_panel = box(screen, 40, 76, 424, 76, CARD, 20);
    lv_obj_t *icon = label(volume_panel, &lv_font_montserrat_28, SOFT, LV_SYMBOL_VOLUME_MID);
    lv_obj_align(icon, LV_ALIGN_LEFT_MID, 20, 0);
    volume_slider = lv_slider_create(volume_panel);
    lv_obj_set_size(volume_slider, 300, 14);
    lv_obj_align(volume_slider, LV_ALIGN_LEFT_MID, 84, 0);
    lv_obj_set_ext_click_area(volume_slider, 24);
    lv_obj_add_event_cb(volume_slider, on_slider, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(volume_slider, on_slider, LV_EVENT_RELEASED, NULL);
    show(volume_panel, false);

    create_setup(screen);
    captions_revision = UINT32_MAX;
    lv_timer_create(animate, 40, NULL);
    ui_update(view);
    animate(NULL);
}

void ui_update(const view_t *view)
{
    uint32_t picture_shown = now.picture_number;
    if (!now.picture) picture_shown = 0;
    now = *view;
    update_state();
    update_captions();
    update_picture(picture_shown);
    update_setup();
    if (!lv_obj_has_state(volume_slider, LV_STATE_PRESSED) && lv_slider_get_value(volume_slider) != now.volume)
        lv_slider_set_value(volume_slider, now.volume, LV_ANIM_OFF);
}
