/*
 * Running a note effect (JIM_MODULE_NOTE, ABI 6) as the host will: chunks of at most 64 frames, the core's clock
 * published before each and moved on after it (the module host's clock alone: support/module_host.h, so the test
 * links jim_module_host), the scripted input delivered between chunks, notes() asked for each chunk's events. What it gives is hashed (frame, type, note, velocity), checked (sorted, inside the chunk,
 * at most JIM_NOTES_MAX, no note ended that wasn't sounding) and kept for the test to look at.
 *
 * Script frames should be multiples of 448 (1, 7 and 64 divide it), so every chunk size delivers them at the same
 * frame: the host delivers a main-loop event at a block's start.
 */
#ifndef JIM_TEST_NOTE_RUNNER_H
#define JIM_TEST_NOTE_RUNNER_H

#include <stdint.h>

#include "jim/module.h"
#include "support/module_host.h"
#include "support/test.h"
#include "support/transport_quiet.h"

#define NOTE_LOG_MAX 4096u

typedef struct note_run {
    jim_event log[NOTE_LOG_MAX]; /* frames absolute */
    uint32_t count;
    uint32_t hash;
    uint8_t sounding[128]; /* notes on, at the end */
    int errors;
} note_run;

typedef struct note_script {
    const jim_event *events; /* frame: absolute */
    uint32_t count;
    uint32_t tempo_at;        /* a tempo change at this frame (0: none) */
    uint16_t tempo;
} note_script;

/* The song's groove in the shared state for the runs that follow (ADR 0014); null: none. */
static const jim_groove *note_run_groove;

static inline void note_run_go(note_run *r, const jim_module *m, void *state, uint32_t state_bytes,
                               const note_script *script, uint32_t frames, uint32_t chunk, uint16_t bpm_x100)
{
    uint8_t *bytes = state;
    for (uint32_t i = 0; i < state_bytes; i++) {
        bytes[i] = 0;
    }
    static jim_transport_status shared; /* the transport service's state (E257), its clock the core's counter's */
    static const jim_transport_service shared_transport = JIM_TRANSPORT_QUIET(&shared);
    jim_host_clock_start(bpm_x100 ? bpm_x100 : 12000u, 4);
    shared = (jim_transport_status){ 0 };
    shared.clock = *jim_host_clock_publish();
    if (note_run_groove) {
        shared.groove = *note_run_groove;
    }
    jim_module_config config = { .max_frames = 64, .transport = bpm_x100 ? &shared_transport : 0 };
    m->init(state, &config);
    r->count = 0;
    r->hash = TEST_HASH_START;
    r->errors = 0;
    for (int n = 0; n < 128; n++) {
        r->sounding[n] = 0;
    }
    uint32_t next = 0;
    for (uint32_t done = 0; done < frames;) {
        while (next < script->count && script->events[next].frame <= done) {
            jim_event e = script->events[next++];
            e.frame = 0;
            m->handle_event(state, &e);
        }
        if (script->tempo_at && script->tempo_at == done) {
            jim_host_clock_tempo(script->tempo);
        }
        const uint32_t n = frames - done < chunk ? frames - done : chunk;
        shared.clock = *jim_host_clock_publish();
        jim_event out[JIM_NOTES_MAX + 1];
        const uint32_t k = m->notes(state, n, out, JIM_NOTES_MAX);
        if (k > JIM_NOTES_MAX) {
            r->errors++;
        }
        for (uint32_t i = 0; i < k && i < JIM_NOTES_MAX; i++) {
            const jim_event *e = &out[i];
            if (e->frame >= n || (i && e->frame < out[i - 1].frame) || e->note > 127u ||
                (e->type != JIM_EVENT_NOTE_ON && e->type != JIM_EVENT_NOTE_OFF)) {
                r->errors++;
                continue;
            }
            if (e->type == JIM_EVENT_NOTE_ON) {
                r->sounding[e->note]++;
            } else if (r->sounding[e->note]) {
                r->sounding[e->note]--;
            } else {
                r->errors++; /* an end with no start */
            }
            const int32_t a = (int32_t)(done + e->frame);
            const int32_t b = (int32_t)(e->type | (uint32_t)e->note << 8 | (uint32_t)e->velocity << 16);
            r->hash = test_hash_stereo(r->hash, &a, &b, 1);
            if (r->count < NOTE_LOG_MAX) {
                r->log[r->count] = *e;
                r->log[r->count++].frame = done + e->frame;
            }
        }
        jim_host_clock_advance(n);
        done += n;
    }
}

/* Notes still on at the end. */
static inline int note_run_hanging(const note_run *r)
{
    int n = 0;
    for (int i = 0; i < 128; i++) {
        n += r->sounding[i];
    }
    return n;
}

/* The first event of `type` and `note` at or after `from`, or -1. */
static inline int32_t note_run_find(const note_run *r, uint8_t type, uint8_t note, uint32_t from)
{
    for (uint32_t i = 0; i < r->count; i++) {
        if (r->log[i].type == type && r->log[i].note == note && r->log[i].frame >= from) {
            return (int32_t)r->log[i].frame;
        }
    }
    return -1;
}

#endif
