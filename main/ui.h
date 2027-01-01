// The screen. Draws what view_t says and calls the app_ functions on a tap,
// nothing else, so test/preview.c can run it on a PC.
#pragma once

#include "live_transcript.h"

#include <stdbool.h>
#include <stdint.h>

enum { SCREEN_WIDTH = 480, SCREEN_HEIGHT = 854 };

#define SETUP_URL "https://dohome.doit.am/p4live/"

typedef enum { CALL_IDLE, CALL_CONNECTING, CALL_LISTENING, CALL_SPEAKING, CALL_STANDBY, CALL_ENDING } call_t;
typedef enum { SETUP_STARTING, SETUP_WAITING, SETUP_PAIRING, SETUP_COMPARE, SETUP_TRUSTED, SETUP_TESTING,
               SETUP_FAILED } setup_stage_t;

typedef struct {
    bool english;
    bool wireless;              // the radio started
    bool online;
    bool configured;            // network and key are set
    char ssid[33];

    call_t call;
    bool muted;
    int seconds;                // length of the call
    char error[128];            // why the last call ended, as the SDK says it
    int heard, played;          // audio levels, 0..32767
    live_transcript_t captions;

    int volume;
    bool camera_available, camera_on;
    const uint16_t *picture;    // RGB565, NULL before the first one
    uint32_t picture_number;
    int picture_width, picture_height;

    bool setup;                 // show the setup screen
    setup_stage_t stage;
    uint32_t code;
    bool changed;               // settings were saved, a restart is due
    char name[24];              // Bluetooth name
} view_t;

void ui_create(const view_t *view);
void ui_update(const view_t *view);

// Implemented by main.c. Called from the LVGL task.
void app_call(void);            // start or end
void app_mute(void);
void app_camera(void);
void app_volume(int percent, bool done);
void app_setup(bool open);
void app_answer(uint32_t code, bool match);
