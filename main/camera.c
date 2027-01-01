#include "camera.h"

#include "driver/ppa.h"
#include "esp_board_manager_includes.h"
#include "esp_cache.h"
#include "esp_h264_enc_single_hw.h"
#include "esp_private/esp_cache_private.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "linux/videodev2.h"

#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

enum {
    SENSOR_W = 1920,
    SENSOR_H = 1080,
    CROP_H = 1056,              // half of it is a multiple of 16, as H.264 wants
    LONG = SENSOR_W / 2,
    SHORT = CROP_H / 2,
    BUFFERS = 3,
    SETTLE = 12,                // frames until exposure is right after power-up
    STREAM_MAX = 64 * 1024,     // largest picture the SDK sends
};

static const char *TAG = "camera";
static int rotation;
static volatile bool wanted;
static bool streaming, mapped;
static int fd = -1;
static void *buffers[BUFFERS];
static ppa_client_handle_t ppa;
static esp_h264_enc_handle_t encoder;
static uint8_t *yuv, *stream;
static size_t yuv_size, small_size;

static SemaphoreHandle_t lock;          // guards preview and preview_number
static uint16_t *small, *preview;
static uint32_t preview_number;

void camera_init(int rotate, bool on)
{
    rotation = rotate;
    wanted = on;
    lock = xSemaphoreCreateMutex();
}

void camera_switch(bool on)
{
    wanted = on;
}

bool camera_on(void)
{
    return wanted;
}

static bool upright(void)
{
    return rotation == 90 || rotation == 270;
}

static bool open_sensor(void)
{
    dev_camera_handle_t *camera = NULL;
    if (esp_board_device_init(ESP_BOARD_DEVICE_NAME_CAMERA) != ESP_OK ||
        esp_board_device_get_handle(ESP_BOARD_DEVICE_NAME_CAMERA, (void **)&camera) != ESP_OK || !camera) {
        ESP_LOGE(TAG, "No camera found");
        return false;
    }
    fd = open(camera->dev_path, O_RDWR);
    if (fd < 0) {
        ESP_LOGE(TAG, "%s: %s", camera->dev_path, strerror(errno));
        return false;
    }
    struct v4l2_format format = {
        .type = V4L2_BUF_TYPE_VIDEO_CAPTURE,
        .fmt.pix = {.width = SENSOR_W, .height = SENSOR_H, .pixelformat = V4L2_PIX_FMT_RGB565},
    };
    struct v4l2_requestbuffers request = {
        .count = BUFFERS, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP,
    };
    if (ioctl(fd, VIDIOC_S_FMT, &format) || format.fmt.pix.width != SENSOR_W || format.fmt.pix.height != SENSOR_H ||
        ioctl(fd, VIDIOC_REQBUFS, &request)) {
        ESP_LOGE(TAG, "1920x1080 RGB565 refused");
        return false;
    }
    for (int i = 0; i < BUFFERS; i++) {
        struct v4l2_buffer buffer = {.index = i, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP};
        if (ioctl(fd, VIDIOC_QUERYBUF, &buffer)) return false;
        buffers[i] = mmap(NULL, buffer.length, PROT_READ | PROT_WRITE, MAP_SHARED, fd, buffer.m.offset);
        if (!buffers[i] || buffers[i] == MAP_FAILED) return false;
    }
    return true;
}

// Everything that stays allocated until the board restarts.
static bool prepare(void)
{
    if (mapped) return true;
    if (fd < 0 && !open_sensor()) {
        if (fd >= 0) close(fd);
        fd = -1;
        return false;
    }
    size_t line = 0;
    esp_cache_get_alignment(MALLOC_CAP_SPIRAM, &line);
    if (line < 64) line = 64;
    yuv_size = ((size_t)LONG * SHORT * 3 / 2 + line - 1) & ~(line - 1);
    small_size = ((size_t)PREVIEW_LONG * PREVIEW_SHORT * 2 + line - 1) & ~(line - 1);
    if (!yuv) yuv = heap_caps_aligned_calloc(line, 1, yuv_size, MALLOC_CAP_SPIRAM);
    // The encoder writes by DMA and wants whole cache lines. The SDK's buffer
    // is not aligned that far.
    if (!stream) stream = heap_caps_aligned_calloc(line, 1, STREAM_MAX, MALLOC_CAP_SPIRAM);
    if (!small) small = heap_caps_aligned_calloc(line, 1, small_size, MALLOC_CAP_SPIRAM);
    if (!preview) preview = heap_caps_calloc(1, small_size, MALLOC_CAP_SPIRAM);
    const ppa_client_config_t client = {.oper_type = PPA_OPERATION_SRM};
    if (!ppa && ppa_register_client(&client, &ppa) != ESP_OK) ppa = NULL;
    if (!encoder) {
        // Every picture stands on its own: one may be skipped or lost.
        const esp_h264_enc_cfg_hw_t cfg = {
            .pic_type = ESP_H264_RAW_FMT_O_UYY_E_VYY,
            .gop = 1,
            .fps = 1,
            .res = {.width = upright() ? SHORT : LONG, .height = upright() ? LONG : SHORT},
            .rc = {.bitrate = 300000, .qp_min = 24, .qp_max = 44},
        };
        if (esp_h264_enc_hw_new(&cfg, &encoder) != ESP_H264_ERR_OK) encoder = NULL;
        if (encoder && esp_h264_enc_open(encoder) != ESP_H264_ERR_OK) {
            esp_h264_enc_del(encoder);
            encoder = NULL;
        }
    }
    mapped = yuv && stream && small && preview && ppa && encoder;
    if (!mapped) ESP_LOGE(TAG, "Scaler or H.264 encoder did not start");
    return mapped;
}

static bool next(struct v4l2_buffer *buffer)
{
    *buffer = (struct v4l2_buffer){.type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP};
    return ioctl(fd, VIDIOC_DQBUF, buffer) == 0;
}

static bool start(void)
{
    for (int i = 0; i < BUFFERS; i++) {
        struct v4l2_buffer buffer = {.index = i, .type = V4L2_BUF_TYPE_VIDEO_CAPTURE, .memory = V4L2_MEMORY_MMAP};
        if (ioctl(fd, VIDIOC_QBUF, &buffer)) return false;
    }
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (ioctl(fd, VIDIOC_STREAMON, &type)) return false;
    streaming = true;
    return true;
}

void camera_close(void *context)
{
    (void)context;
    if (!streaming) return;
    int type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    ioctl(fd, VIDIOC_STREAMOFF, &type);
    streaming = false;
}

static ppa_srm_rotation_angle_t angle(void)
{
    return rotation == 90    ? PPA_SRM_ROTATION_ANGLE_90
           : rotation == 180 ? PPA_SRM_ROTATION_ANGLE_180
           : rotation == 270 ? PPA_SRM_ROTATION_ANGLE_270
                             : PPA_SRM_ROTATION_ANGLE_0;
}

static bool convert(void *frame)
{
    ppa_srm_oper_config_t op = {
        .in = {.buffer = frame, .pic_w = SENSOR_W, .pic_h = SENSOR_H, .block_w = SENSOR_W, .block_h = CROP_H,
               .block_offset_y = (SENSOR_H - CROP_H) / 2, .srm_cm = PPA_SRM_COLOR_MODE_RGB565},
        .out = {.buffer = yuv, .buffer_size = yuv_size, .pic_w = upright() ? SHORT : LONG,
                .pic_h = upright() ? LONG : SHORT, .srm_cm = PPA_SRM_COLOR_MODE_YUV420,
                .yuv_range = PPA_COLOR_RANGE_LIMIT, .yuv_std = PPA_COLOR_CONV_STD_RGB_YUV_BT601},
        .rotation_angle = angle(),
        .scale_x = 0.5f,
        .scale_y = 0.5f,
        .mode = PPA_TRANS_MODE_BLOCKING,
    };
    if (ppa_do_scale_rotate_mirror(ppa, &op) != ESP_OK) return false;

    op.out = (typeof(op.out)){.buffer = small, .pic_w = upright() ? PREVIEW_SHORT : PREVIEW_LONG,
                              .pic_h = upright() ? PREVIEW_LONG : PREVIEW_SHORT, .srm_cm = PPA_SRM_COLOR_MODE_RGB565};
    op.out.buffer_size = small_size;
    op.scale_x = op.scale_y = 0.125f;
    if (ppa_do_scale_rotate_mirror(ppa, &op) != ESP_OK) return true;       // the model still gets its picture
    xSemaphoreTake(lock, portMAX_DELAY);
    memcpy(preview, small, (size_t)PREVIEW_LONG * PREVIEW_SHORT * 2);
    preview_number++;
    xSemaphoreGive(lock);
    return true;
}

esp_err_t camera_capture(void *context, uint8_t *annex_b, size_t capacity, size_t *length)
{
    *length = 0;
    if (!wanted) {
        camera_close(context);
        return ESP_OK;
    }
    if (!prepare()) return ESP_FAIL;
    bool fresh = !streaming;
    if (fresh && !start()) return ESP_FAIL;

    // The queue still holds pictures from a second ago. Hand those back and
    // wait for a new one; after power-up, until the exposure has settled.
    struct v4l2_buffer buffer;
    for (int skip = fresh ? SETTLE : BUFFERS; skip > 0; skip--) {
        if (!next(&buffer)) return ESP_FAIL;
        ioctl(fd, VIDIOC_QBUF, &buffer);
    }
    if (!next(&buffer)) return ESP_FAIL;
    bool ok = !(buffer.flags & V4L2_BUF_FLAG_ERROR) && convert(buffers[buffer.index]);
    ioctl(fd, VIDIOC_QBUF, &buffer);
    if (!ok) return ESP_FAIL;

    esp_h264_enc_in_frame_t in = {.raw_data = {.buffer = yuv, .len = (uint32_t)LONG * SHORT * 3 / 2}};
    esp_h264_enc_out_frame_t out = {.raw_data = {.buffer = stream, .len = STREAM_MAX}};
    esp_h264_err_t err = esp_h264_enc_process(encoder, &in, &out);
    if (err != ESP_H264_ERR_OK || out.frame_type != ESP_H264_FRAME_TYPE_IDR || !out.length || out.length > capacity) {
        ESP_LOGW(TAG, "H.264 encoder: %d, %u bytes", err, (unsigned)out.length);
        return ESP_FAIL;
    }
    memcpy(annex_b, stream, out.length);
    *length = out.length;
    return ESP_OK;
}

uint32_t camera_preview(uint32_t seen, uint16_t *out, int *width, int *height)
{
    if (!lock) return 0;
    xSemaphoreTake(lock, portMAX_DELAY);
    uint32_t number = preview_number;
    if (number && number != seen) memcpy(out, preview, (size_t)PREVIEW_LONG * PREVIEW_SHORT * 2);
    xSemaphoreGive(lock);
    *width = upright() ? PREVIEW_SHORT : PREVIEW_LONG;
    *height = upright() ? PREVIEW_LONG : PREVIEW_SHORT;
    return number;
}
