/*
 * ADR 0013's contract, for every in-tree module: its state may be moved between process() calls. Each module runs
 * from one copy of its state for a while; the state is then copied elsewhere and the first copy wiped, and the moved
 * copy must sound exactly as a copy that never moved (and hold no pointer into either copy). The core relies on this
 * when it moves a source into its role's fast share (core/os/src/audio.c, CMD_MOVE); a module that breaks it would
 * keep running in slow memory on the unit (the core checks for pointers before moving), and fail here first.
 */
#include "jim/engines/arp.h"
#include "jim/engines/chef.h"
#include "jim/engines/delay.h"
#include "jim/engines/drive.h"
#include "jim/engines/filter.h"
#include "jim/engines/opto.h"
#include "jim/engines/fwfft.h"
#include "jim/engines/moon.h"
#include "jim/engines/drumsampler.h"
#include "jim/engines/drumsynth.h"
#include "jim/engines/endless.h"
#include "jim/engines/eq.h"
#include "jim/engines/lfo.h"
#include "jim/engines/input_line.h"
#include "jim/engines/input_mic.h"
#include "jim/engines/input_radio.h"
#include "jim/engines/input_usb.h"
#include "jim/engines/library.h"
#include "jim/engines/metronome.h"
#include "jim/engines/mixer.h"
#include "jim/engines/recorder.h"
#include "jim/engines/reverb.h"
#include "jim/engines/sampler.h"
#include "jim/engines/sine.h"
#include "jim/engines/gears.h"
#include "jim/engines/bricks.h"
#include "jim/engines/halo.h"
#include "jim/engines/tape.h"
#include "jim/engines/sink.h"
#include "jim/engines/hottub.h"
#include "support/state_host.h"
#include "support/test.h"

#define BLOCK 64u
#define BLOCKS 24u /* before the move, and again after */
#define STATE_MAX 8192u
#define BULK (1u << 20) /* less than some ask for: the ABI allows it */
#define TRACKS 8u

static _Alignas(32) uint8_t moving[STATE_MAX], moved[STATE_MAX], still[STATE_MAX];
static _Alignas(32) uint8_t bulk_moving[BULK], bulk_still[BULK];
static _Alignas(32) uint8_t audio_scratch[1024], idle_scratch[16384];
static jim_album_status album_moving, album_still;
static const jim_album_service album_moving_service = { .state = &album_moving }, album_still_service = { .state = &album_still };
static jim_tracks_status lent; /* the tracks service's state (E285) */
static const jim_tracks_service lent_service = { .state = &lent };
static q31 in[BLOCK], left[BLOCK], right[BLOCK];
static q31 track_mem[TRACKS][BLOCK];
static q31 *const tracks[TRACKS] = { track_mem[0], track_mem[1], track_mem[2], track_mem[3],
                                     track_mem[4], track_mem[5], track_mem[6], track_mem[7] };

static uint32_t mix(uint32_t h, const q31 *p, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        h = (h ^ (uint32_t)p[i]) * 0x01000193u;
    }
    return h;
}

static void clear(void *p, uint32_t n)
{
    uint8_t *b = p;
    for (uint32_t i = 0; i < n; i++) {
        b[i] = 0;
    }
}

static int has_tracks(const jim_module *e)
{
    return e->kind == JIM_MODULE_TAPE || e->kind == JIM_MODULE_MIXER;
}

static void start(const jim_module *e, void *state, void *bulk, jim_album_status *album)
{
    clear(state, STATE_MAX);
    clear(bulk, BULK);
    clear(album, sizeof *album);
    lent.count = lent.lent = TRACKS;
    for (uint32_t t = 0; t < TRACKS; t++) {
        lent.track[t] = tracks[t];
    }
    const jim_module_config config = {
        .max_frames = BLOCK,
        .bulk = e->bulk_size ? bulk : 0,
        .bulk_bytes = e->bulk_size ? (e->bulk_size < BULK ? e->bulk_size : BULK) : 0u,
        .idle_scratch = idle_scratch,
        .idle_scratch_bytes = sizeof idle_scratch,
        .audio_scratch = audio_scratch,
        .audio_scratch_bytes = sizeof audio_scratch,
        .tracks = has_tracks(e) ? &lent_service : 0,
        .album = e->kind != JIM_MODULE_RECORDER ? 0 : album == &album_moving ? &album_moving_service
                                                                              : &album_still_service,
        .transport = &host_transport,
    };
    e->init(state, &config);
    const jim_event on = { 0, JIM_EVENT_NOTE_ON, 60, 100, 0, 0 };
    const jim_event level = { 0, JIM_EVENT_PARAM, 0, 0, 0, Q15_MAX / 2 };
    e->handle_event(state, &level);
    e->handle_event(state, &on);
}

/* One block of whatever the module does on the audio path; its output into the hash. */
static uint32_t run(const jim_module *e, void *state, uint32_t block, uint32_t h)
{
    for (uint32_t i = 0; i < BLOCK; i++) {
        in[i] = (q31)(((block * BLOCK + i) * 0x01000193u) & 0x0FFFFFFFu) - 0x08000000; /* the same input each run */
        left[i] = right[i] = 0;
    }
    if (e->notes) {
        jim_event out[JIM_NOTES_MAX];
        const uint32_t n = e->notes(state, BLOCK, out, JIM_NOTES_MAX);
        for (uint32_t k = 0; k < n; k++) {
            h = (h ^ ((uint32_t)out[k].frame << 16 | (uint32_t)out[k].note << 8 | out[k].type)) * 0x01000193u;
        }
    }
    if (e->modulate) {
        h = (h ^ (uint32_t)(uint16_t)e->modulate(state, BLOCK)) * 0x01000193u;
    }
    if (has_tracks(e) && e->process) { /* its tracks lent: a multitrack writes them, a mixer reads them */
        for (uint32_t t = 0; t < TRACKS; t++) {
            for (uint32_t i = 0; i < BLOCK; i++) {
                track_mem[t][i] = in[i] >> (t + 1u);
            }
        }
        e->process(state, in, in, left, right, BLOCK);
        for (uint32_t t = 0; t < TRACKS; t++) {
            h = mix(h, track_mem[t], BLOCK);
        }
    } else if (e->process) {
        e->process(state, in, in, left, right, BLOCK);
    }
    h = mix(h, left, BLOCK);
    return mix(h, right, BLOCK);
}

static int points_into(const void *state, uint32_t bytes, const void *lo, uint32_t span)
{
    const uintptr_t a = (uintptr_t)lo, b = a + span;
    const uintptr_t *w = state;
    for (uint32_t k = 0; k < bytes / sizeof(uintptr_t); k++) {
        if (w[k] >= a && w[k] < b) {
            return 1;
        }
    }
    return 0;
}

static void check_module(const jim_module *e)
{
    test_print("     ");
    test_print(e->name);
    test_print("\n");
    CHECK(e->state_size <= STATE_MAX);
    if (e->state_size > STATE_MAX) {
        return;
    }
    host_reset(0, 12000, 4);
    start(e, still, bulk_still, &album_still);
    host_reset(0, 12000, 4);
    start(e, moving, bulk_moving, &album_moving);
    uint32_t h_still = 0x811C9DC5u, h_moved = 0x811C9DC5u;
    for (uint32_t b = 0; b < BLOCKS; b++) {
        h_still = run(e, still, b, h_still);
        h_moved = run(e, moving, b, h_moved);
    }
    CHECK(!points_into(moving, e->state_size, moving, STATE_MAX)); /* no pointer into itself */
    for (uint32_t i = 0; i < STATE_MAX; i++) {                       /* moved, the old copy wiped */
        moved[i] = moving[i];
        moving[i] = 0xA5u;
    }
    for (uint32_t b = BLOCKS; b < 2u * BLOCKS; b++) {
        h_still = run(e, still, b, h_still);
        h_moved = run(e, moved, b, h_moved);
    }
    CHECK(!points_into(moved, e->state_size, moving, STATE_MAX)); /* nothing left pointing at the old copy */
    CHECK(h_moved == h_still); /* and it sounds the same */
}

static void test_every_module(void)
{
    static const jim_module *const modules[] = {
        &jim_engine_gears,      &jim_engine_sine,  &jim_engine_sampler, &jim_engine_drumsynth, &jim_engine_drumsampler,
        &jim_engine_library,  &jim_engine_endless, &jim_engine_arp,   &jim_engine_metronome, &jim_engine_mixer,
        &jim_engine_recorder, &jim_engine_delay, &jim_engine_reverb,  &jim_engine_lfo,       &jim_engine_tape,
        &jim_engine_drive,    &jim_engine_eq,
        &jim_engine_opto,     &jim_engine_filter,
        &jim_engine_sink,     &jim_engine_hottub,
        &jim_engine_bricks,
        &jim_engine_fwfft,    &jim_engine_moon,
        &jim_engine_chef,     &jim_engine_halo,
        &jim_engine_input_mic, &jim_engine_input_line, &jim_engine_input_usb, &jim_engine_input_radio, /* E212 */
    };
    for (unsigned i = 0; i < sizeof modules / sizeof modules[0]; i++) {
        check_module(modules[i]);
    }
}

int main(void)
{
    RUN(test_every_module);
    return test_summary();
}
