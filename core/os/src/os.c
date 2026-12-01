/*
 * The first JimOS shell (developer-experience.md, step 1): the four mode
 * keys choose a mode, the four encoders each move a value per mode, and
 * holding help shows what the controls do. No modules or sound yet; it is
 * the frame the module platform (M4) fills in. Drawn only with the UI kit.
 */
#include "jim/hal.h"
#include "jim/os.h"
#include "jim/ui.h"
#include "audio.h"
#include "safe_finder.h"

enum { MODE_SYNTH, MODE_DRUM, MODE_MULTITRACK, MODE_MASTER, MODE_COUNT };

static const char *const mode_names[MODE_COUNT] = { "synth", "drum", "multitrack", "master" };

#define VALUE_MAX 100

/* The screen blanker (E47): the panel is an OLED, and a still picture held for hours burns in. After SLEEP_MS
 * without input the screen goes black but for one dim dot that moves every DOT_MS; the first input wakes it and
 * does nothing else. */
#define SLEEP_MS 30000u
static void send_param(int e);
#define DOT_MS 2000u

static struct {
    int width, height;
    int mode;
    int values[MODE_COUNT][JIM_ENCODER_COUNT];
    int help;   /* the help key is held */
    int shift;  /* the shift key is held */
    int finder; /* the safe-area finder is open (shift + help, E42) */
    char status[JIM_UI_VALUE_MAX];
    int octave;                /* -2..2: left and right */
    uint8_t held[24];          /* the MIDI note each keyboard key started, 0 if up */
    uint32_t last_input; /* ms */
    int asleep;
    uint32_t next_dot;   /* ms */
    uint32_t seed;
    int dot_x, dot_y;
    int dirty;
    uint32_t frames;
} os;

void jim_os_draw(const jim_canvas *c)
{
    jim_ui_begin();
    if (os.asleep) {
        jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
        jim_fill(c, os.dot_x, os.dot_y, os.dot_x + 2, os.dot_y + 2, JIM_DARK);
        jim_ui_note("sleep", "asleep", os.dot_x, os.dot_y, 2, 2);
        return;
    }
    if (os.finder) {
        jim_safe_finder_draw(c);
        return;
    }
    jim_fill(c, 0, 0, os.width, os.height, JIM_BLACK);
    jim_ui_header(c, "jimos", mode_names[os.mode]);
    jim_ui_header_battery(c, jim_hal_battery_percent());
    const jim_rect a = jim_ui_safe();
    const int cell = (a.x1 - a.x0) / JIM_ENCODER_COUNT, top = a.y0 + JIM_UI_HEADER_H + 10;
    const int height = a.y1 - JIM_UI_STATUS_H - 4 - top;
    for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
        jim_ui_encoder_bar(c, (jim_encoder)e, a.x0 + e * cell, top, cell, height, os.values[os.mode][e], VALUE_MAX);
    }
    jim_ui_status(c, os.status);
    if (os.help) {
        static const char *const lines[] = {
            "synth drum tape mixer: mode",
            "encoders: values of this mode",
            "hold help: this page",
        };
        jim_ui_help(c, "help", lines, 3);
    }
}

static void present(void)
{
    jim_hal_present();
    os.frames++;
    os.dirty = 0;
}

void jim_os_start(int width, int height, jim_rect safe, uint32_t now_ms)
{
    (void)now_ms;
    os.width = width;
    os.height = height;
    jim_ui_set_safe(safe);
    os.mode = MODE_SYNTH;
    for (int m = 0; m < MODE_COUNT; m++) {
        for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
            os.values[m][e] = VALUE_MAX / 2;
        }
    }
    os.octave = 0;
    for (int k = 0; k < 24; k++) {
        os.held[k] = 0;
    }
    for (int e = 0; e < JIM_ENCODER_COUNT; e++) {
        send_param(e); /* the engine starts where the screen does */
    }
    os.last_input = now_ms;
    os.asleep = 0;
    os.seed = 12345u;
    os.help = 0;
    os.shift = 0;
    os.finder = 0;
    os.frames = 0;
    jim_str_copy(os.status, JIM_UI_VALUE_MAX, "ready");
    jim_hal_log(JIM_LOG_INFO, "os", "JimOS " JIM_OS_VERSION " started");
    present();
}

/* The keyboard: f3 (the lowest key) is MIDI 53. */
#define LOWEST_NOTE 53

static void send_param(int e)
{
    const jim_event ev = { 0, JIM_EVENT_PARAM, 0, 0, (uint8_t)e, (q15)(os.values[MODE_SYNTH][e] * Q15_MAX / VALUE_MAX) };
    jim_audio_send(&ev);
}

static void play(jim_key key, int down)
{
    const int k = key - JIM_KEY_NOTE_0;
    if (down) {
        const int note = LOWEST_NOTE + k + 12 * os.octave;
        os.held[k] = (uint8_t)note;
        const jim_event ev = { 0, JIM_EVENT_NOTE_ON, (uint8_t)note, 100, 0, 0 };
        jim_audio_send(&ev);
    } else if (os.held[k]) {
        const jim_event ev = { 0, JIM_EVENT_NOTE_OFF, os.held[k], 0, 0, 0 };
        jim_audio_send(&ev);
        os.held[k] = 0;
    }
}

void jim_os_input(const jim_input *event, uint32_t now_ms)
{
    os.last_input = now_ms;
    if (os.asleep) {
        os.asleep = 0; /* the first input only wakes the screen */
        os.dirty = 1;
        jim_hal_log(JIM_LOG_INFO, "os", "screen awake");
        return;
    }
    if (os.finder && event->kind == JIM_INPUT_TURN) {
        os.dirty |= jim_safe_finder_turn(event);
        return;
    }
    if (event->kind == JIM_INPUT_TURN) {
        if (event->id >= JIM_ENCODER_COUNT) {
            return;
        }
        int *value = &os.values[os.mode][event->id];
        *value += event->delta;
        *value = *value < 0 ? 0 : *value > VALUE_MAX ? VALUE_MAX : *value;
        if (os.mode == MODE_SYNTH) {
            send_param(event->id); /* the synth's four parameters (E48) */
        }
        char number[12];
        jim_decimal(number, *value);
        jim_str_copy(os.status, JIM_UI_VALUE_MAX, jim_encoder_name((jim_encoder)event->id));
        jim_str_append(os.status, JIM_UI_VALUE_MAX, " ");
        jim_str_append(os.status, JIM_UI_VALUE_MAX, number);
        os.dirty = 1;
        return;
    }
    const jim_key key = (jim_key)event->id;
    const char *name = jim_key_name(key);
    if (!name[0]) {
        return;
    }
    const int down = event->kind == JIM_INPUT_KEY_DOWN;
    jim_str_copy(os.status, JIM_UI_VALUE_MAX, name);
    jim_str_append(os.status, JIM_UI_VALUE_MAX, down ? " down" : " up");
    jim_hal_log(JIM_LOG_DEBUG, "input", os.status);
    if (key >= JIM_KEY_NOTE_0 && key <= JIM_KEY_NOTE_LAST) {
        play(key, down); /* the keyboard plays in every mode, as on the OP-1 */
    } else if (down && (key == JIM_KEY_LEFT || key == JIM_KEY_RIGHT)) {
        os.octave += key == JIM_KEY_RIGHT ? 1 : -1;
        os.octave = os.octave < -2 ? -2 : os.octave > 2 ? 2 : os.octave;
        char n[12];
        jim_decimal(n, os.octave);
        jim_str_copy(os.status, JIM_UI_VALUE_MAX, "octave ");
        jim_str_append(os.status, JIM_UI_VALUE_MAX, n);
    } else if (key == JIM_KEY_SHIFT) {
        os.shift = down;
    } else if (key == JIM_KEY_HELP && down && (os.shift || os.finder)) {
        /* shift + help: the safe-area finder (E42); help (with or without shift) closes it, applying its rect */
        if (os.finder) {
            jim_ui_set_safe(jim_safe_finder_rect());
            jim_hal_log(JIM_LOG_INFO, "safe", "finder closed; its rect is the safe area until restart");
        } else {
            jim_safe_finder_open(jim_ui_safe(), os.width, os.height);
        }
        os.finder = !os.finder;
        os.help = 0;
    } else if (os.finder) {
        /* other keys do nothing while the finder is open */
    } else if (key == JIM_KEY_HELP) {
        os.help = down;
    } else if (down && key >= JIM_KEY_SYNTH && key <= JIM_KEY_MIXER) {
        os.mode = key - JIM_KEY_SYNTH;
        char line[JIM_UI_VALUE_MAX];
        jim_str_copy(line, JIM_UI_VALUE_MAX, "mode ");
        jim_str_append(line, JIM_UI_VALUE_MAX, mode_names[os.mode]);
        jim_hal_log(JIM_LOG_INFO, "os", line);
    }
    os.dirty = 1;
}

static void move_dot(uint32_t now_ms)
{
    const jim_rect a = jim_ui_safe();
    os.seed = os.seed * 1103515245u + 12345u;
    os.dot_x = a.x0 + (int)((os.seed >> 16) % (uint32_t)(a.x1 - a.x0 - 2));
    os.seed = os.seed * 1103515245u + 12345u;
    os.dot_y = a.y0 + (int)((os.seed >> 16) % (uint32_t)(a.y1 - a.y0 - 2));
    os.next_dot = now_ms + DOT_MS;
    os.dirty = 1;
}

void jim_os_tick(uint32_t now_ms)
{
    if (!os.asleep && now_ms - os.last_input >= SLEEP_MS) {
        os.asleep = 1;
        os.help = 0;
        jim_hal_log(JIM_LOG_INFO, "os", "screen asleep (no input for 30 s)");
        move_dot(now_ms);
    } else if (os.asleep && (int32_t)(now_ms - os.next_dot) >= 0) {
        move_dot(now_ms);
    }
    if (os.dirty) {
        present();
    }
}

uint32_t jim_os_frames(void)
{
    return os.frames;
}
