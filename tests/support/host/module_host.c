/*
 * The module host (support/module_host.h): the real core in a test's process, a module put where its kind belongs
 * and played. This file is the core's side of it: it may ask the core's own headers; a module's test asks only
 * module_host.h. The HAL is tests/support/hal_none.c (nothing behind it), but for the log: the core's last warning
 * is kept and printed when a call here is refused, so the refusal says why.
 */
#include "support/module_host.h"

#include "jim/dsp/groove.h"
#include "jim/hal.h"
#include "jim/input.h"
#include "jim/os.h"
#include "jim/ui.h"
#include "support/test.h"

#include "../../../core/os/src/audio.h" /* an event to a place, a request to the reducer, the published transport */
#include "../../../core/os/src/clock.h"
#include "place.h"

#ifdef JIM_TEST_HOST
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#endif

#define W 320
#define H 160
#define PUT_MAX 16u

static uint32_t now_ms, ms_part; /* ms_part: frames x 1000 not yet a millisecond (of 44100) */
static const jim_module *put[PUT_MAX];
static unsigned put_count;
static const q31 *input_left, *input_right;
static uint32_t input_frames;
static int input_given;

/* The core's last warning, kept: printed when a call here is refused, so the refusal says why. (Every warning as it
 * comes would also print what a core with no storage and nothing installed says of itself.) */
static char warned[160];

void jim_hal_log(jim_log_level level, const char *from, const char *text)
{
    if (level >= JIM_LOG_WARN) {
        unsigned n = 0;
        for (const char *part = from; n < sizeof warned - 3u && *part; part++) {
            warned[n++] = *part;
        }
        warned[n++] = ':';
        warned[n++] = ' ';
        for (; n < sizeof warned - 1u && *text; text++) {
            warned[n++] = *text;
        }
        warned[n] = 0;
    }
}

static int refused(const char *what)
{
    test_print("     module host: ");
    test_print(what);
    test_print(" refused");
    if (warned[0]) {
        test_print(" (the core's log: ");
        test_print(warned);
        test_print(")");
    }
    test_print("\n");
    return -1;
}

static void pass(uint32_t frames)
{
    ms_part += frames * 1000u;
    while (ms_part >= 44100u) {
        ms_part -= 44100u;
        now_ms++;
    }
    jim_os_tick(now_ms);
}

void jim_host_run(q31 *left, q31 *right, uint32_t frames, uint32_t block)
{
    static q31 none_left[JIM_OS_AUDIO_MAX], none_right[JIM_OS_AUDIO_MAX];
    static const q31 silence[JIM_OS_AUDIO_MAX];
    if (block < 1u || block > JIM_OS_AUDIO_MAX) {
        test_fail_at(__FILE__, __LINE__, "jim_host_run: a block is 1..512 frames");
        return;
    }
    for (uint32_t done = 0; done < frames;) {
        const uint32_t n = frames - done < block ? frames - done : block;
        if (input_given) {
            if (input_frames >= n) {
                jim_os_audio_in(input_left, input_right, n);
                input_left += n;
                input_right += n;
                input_frames -= n;
            } else { /* its end: silence (a block is all input or none: give input in whole blocks) */
                input_frames = 0;
                jim_os_audio_in(silence, silence, n);
            }
        }
        jim_os_audio(left ? left + done : none_left, right ? right + done : none_right, n);
        pass(n);
        done += n;
    }
}

static void settle(void)
{
    jim_host_run(0, 0, 256, 64);
}

void jim_host_start(void)
{
    static int started;
    if (!started) {
        static _Alignas(32) uint8_t fast[65536], fast_more[65536];
        static _Alignas(32) uint8_t slow[32u << 20]; /* a tape's and a recorder's big memory fit (the unit: 20 MB) */
        static _Alignas(32) uint8_t idle_scratch[16384];
        static uint64_t audio_scratch[1024 / 8];
        started = 1;
        jim_os_memory(fast, sizeof fast, slow, sizeof slow);
        jim_os_memory_fast_more(fast_more, sizeof fast_more);
        jim_os_idle_scratch(idle_scratch, sizeof idle_scratch);
        jim_os_audio_scratch(audio_scratch, sizeof audio_scratch);
        jim_os_start(W, H, (jim_rect){ 0, 0, W, H }, now_ms);
        jim_ui_set_recording(1);
        settle();
        jim_host_press("synth");
        return;
    }
    for (unsigned i = put_count; i-- > 0;) {
        (void)jim_host_remove(put[i]);
    }
    put_count = 0;
    input_given = 0;
    input_frames = 0;
    (void)jim_audio_request(JIM_ACTION_STOP, 0);
    (void)jim_audio_request(JIM_ACTION_ARM, 0);
    (void)jim_audio_request(JIM_ACTION_SET_TEMPO, JIM_CLOCK_BPM_START); /* the rate back to 1 with it */
    (void)jim_audio_request(JIM_ACTION_SET_METER, 4);
    (void)jim_audio_request(JIM_ACTION_SET_GROOVE, JIM_GROOVE_ACTION(JIM_GROOVE_SWING16, 0));
    settle(); /* the tempo followed before the clock is moved: the song's start is then a tick's start */
    (void)jim_audio_request(JIM_ACTION_LOCATE, 0);
    settle();
    jim_host_press("synth"); /* the shell back on the page it starts on */
}

/* Declared, as its file's header would say it (a module added as a library, jim_os_module_add, has no manifest and
 * so no capability), then into its kind's list, where the pages' lists find it. */
int jim_host_add(const jim_module *m, uint32_t declares)
{
    if (jim_os_module_find(m->id) == m) {
        return 0;
    }
    const char *no = jim_audio_refusal(m);
    warned[0] = 0;
    if (no || jim_os_module_declare(m, declares) != 0 || jim_audio_add(m) != 0) {
        return refused(no ? no : "more than eight modules a program:");
    }
    settle();
    return 0;
}

#ifdef JIM_TEST_HOST
static void release_library(void *handle)
{
    dlclose(handle);
}

/* A module file's host library from its bytes (jim_os_module_host), as the simulator opens one: written to a
 * temporary file, opened, the file removed (mapped: it isn't needed). */
static const jim_module *open_library(const void *bytes, uint32_t n, void **handle, void (**release)(void *handle))
{
    const char *tmp = getenv("TMPDIR");
    char path[1200];
    snprintf(path, sizeof path, "%s/jimos-host-module-XXXXXX", tmp && tmp[0] ? tmp : "/tmp");
    const int out = mkstemp(path);
    if (out < 0) {
        return 0;
    }
    const int bad = write(out, bytes, n) != (ssize_t)n;
    close(out);
    void *h = bad ? 0 : dlopen(path, RTLD_NOW | RTLD_LOCAL);
    unlink(path);
    if (!h) {
        jim_hal_log(JIM_LOG_WARN, "module host", bad ? "can't write the library" : dlerror());
        return 0;
    }
    const jim_module *(*entry)(void) = 0;
    *(void **)&entry = dlsym(h, "jim_module_entry");
    const jim_module *m = entry ? entry() : 0;
    if (!m) {
        dlclose(h);
        return 0;
    }
    *handle = h;
    *release = release_library;
    return m;
}

const jim_module *jim_host_install(const char *id)
{
    static int hosted;
    const jim_module *have = jim_os_module_find(id);
    if (have) {
        return have;
    }
    const char *dir = getenv("JIMOS_HOST_MODULES");
    warned[0] = 0;
    if (!dir || !dir[0]) {
        (void)refused("JIMOS_HOST_MODULES names no folder of module files: an install");
        return 0;
    }
    if (!hosted) {
        hosted = 1;
        jim_os_module_host(open_library);
    }
    char path[1400], why[96] = "";
    snprintf(path, sizeof path, "%s/%s.jmod", dir, id);
    FILE *f = fopen(path, "rb");
    long n = -1;
    if (f && fseek(f, 0, SEEK_END) == 0) {
        n = ftell(f);
        fseek(f, 0, SEEK_SET);
    }
    void *data = n > 0 ? malloc((size_t)n) : 0; /* kept: the core may hold on to it while the module runs */
    const int ok = data && fread(data, 1, (size_t)n, f) == (size_t)n;
    if (f) {
        fclose(f);
    }
    if (!ok || jim_os_module_load(data, (uint32_t)n, "test", why, sizeof why) != 0) {
        (void)refused(ok ? why : path);
        free(data);
        return 0;
    }
    settle();
    return jim_os_module_find(id);
}
#else
const jim_module *jim_host_install(const char *id)
{
    (void)id;
    return 0; /* no files in the Blackfin simulator */
}
#endif

int jim_host_put(const jim_module *m, const int16_t *values)
{
    warned[0] = 0;
    if (jim_place_put(m, values, settle) != 0) {
        return refused(m->name ? m->name : "a put");
    }
    unsigned i = 0;
    while (i < put_count && put[i] != m) {
        i++;
    }
    if (i == put_count && put_count < PUT_MAX) {
        put[put_count++] = m;
    }
    return 0;
}

int jim_host_remove(const jim_module *m)
{
    const jim_place at = jim_place_of(m);
    int r = -1;
    if (at.unit == JIM_UNITS || jim_os_slot_module(at.unit, at.place) != m) {
        return -1;
    }
    if (m->kind == JIM_MODULE_EFFECT) {
        r = jim_os_remove(at.unit, at.place);
    } else if (m->kind != JIM_MODULE_SYNTH && m->kind != JIM_MODULE_DRUM && m->kind != JIM_MODULE_INPUT) {
        r = jim_os_put(at.unit, at.place, 0);
    }
    settle();
    return r;
}

void jim_host_event(const jim_module *m, const jim_event *event)
{
    const jim_place at = jim_place_of(m);
    jim_event e = *event;
    e.frame = 0;
    if (at.unit == JIM_UNITS || jim_audio_send_to(at.unit, at.place, &e) != 0) {
        test_fail_at(__FILE__, __LINE__, "jim_host_event: no place for it, or the core's queue is full");
    }
}

void jim_host_key(const char *name, int down)
{
    const jim_key key = jim_key_from_name(name);
    if (key == JIM_KEY_NONE) {
        test_fail_at(__FILE__, __LINE__, name);
        return;
    }
    const jim_input e = { down ? JIM_INPUT_KEY_DOWN : JIM_INPUT_KEY_UP, (uint8_t)key, 0 };
    jim_os_input(&e, now_ms);
}

void jim_host_press(const char *name)
{
    jim_host_key(name, 1);
    settle();
    jim_host_key(name, 0);
}

void jim_host_turn(const char *encoder, int detents)
{
    const jim_encoder id = jim_encoder_from_name(encoder);
    if (id == JIM_ENCODER_COUNT) {
        test_fail_at(__FILE__, __LINE__, encoder);
        return;
    }
    const jim_input e = { JIM_INPUT_TURN, (uint8_t)id, (int8_t)detents };
    jim_os_input(&e, now_ms);
}

void jim_host_note(uint8_t note, uint8_t velocity)
{
    jim_os_midi(velocity ? 0x90 : 0x80, note, velocity);
}

void jim_host_input(const q31 *left, const q31 *right, uint32_t frames)
{
    input_given = 1;
    input_left = left;
    input_right = right;
    input_frames = left && right ? frames : 0u;
}

void jim_host_locate(uint32_t frames)
{
    if (jim_audio_request(JIM_ACTION_LOCATE, (int32_t)frames) != 0) {
        test_fail_at(__FILE__, __LINE__, "jim_host_locate: the core's queue is full");
    }
}

const jim_transport_status *jim_host_transport(void)
{
    static jim_transport_status now;
    jim_audio_state(&now);
    return &now;
}

const char *jim_host_ui(const char *name)
{
    static jim_rgb565 pixels[W * H];
    const jim_canvas screen = { pixels, W, H, W, 0, 0, 0 };
    jim_os_tick(now_ms);
    jim_os_draw(&screen);
    const jim_ui_item *item = jim_ui_find(name);
    return item ? item->value : 0;
}

/* ---- the core's clock alone ---- */

static jim_clock_counter clock_alone;

void jim_host_clock_start(uint16_t bpm_x100, uint8_t beats_per_bar)
{
    jim_clock_init(&clock_alone, bpm_x100, beats_per_bar);
}

void jim_host_clock_tempo(uint16_t bpm_x100)
{
    jim_clock_set_tempo(&clock_alone, bpm_x100);
}

const jim_clock *jim_host_clock_publish(void)
{
    return jim_clock_publish(&clock_alone);
}

void jim_host_clock_advance(uint32_t frames)
{
    jim_clock_advance(&clock_alone, frames);
}
