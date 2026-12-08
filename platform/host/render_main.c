/*
 * jimos-render: render an engine through a scenario to a WAV file.
 *
 *   jimos-render [scenario] [out.wav] [engine] [INDEX=VALUE...]   defaults: chords, jimos.wav, sine; each INDEX=VALUE
 *   sets a parameter at the first frame
 *
 * The audio is bit-identical to what the Blackfin build computes.
 */
#include <stdio.h>
#include <stdlib.h>

#include <string.h>

#include "jim/engines/sine.h"
#include "jim/engines/gears.h"
#include "jim/engines/toad.h"
#include "jim/engines/bricks.h"
#include "jim/engines/collage.h"
#include "jim/engines/sink.h"
#include "jim/engines/hottub.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "wav.h"

#define BLOCK 32u

int main(int argc, char **argv)
{
    const char *scenario_name = argc > 1 ? argv[1] : "chords";
    const char *out_path = argc > 2 ? argv[2] : "jimos.wav";
    const char *engine_name = argc > 3 ? argv[3] : "sine";

    const jim_scenario *scenario = jim_scenario_find(scenario_name);
    if (!scenario) {
        fprintf(stderr, "unknown scenario '%s' (try: chords, stress16)\n", scenario_name);
        return 2;
    }

    static const struct { const char *name; const jim_module *engine; } engines[] = {
        { "sine", &jim_engine_sine }, { "gears", &jim_engine_gears }, { "toad", &jim_engine_toad }, { "collage", &jim_engine_collage },
        { "sink", &jim_engine_sink }, { "hottub", &jim_engine_hottub },
        { "bricks", &jim_engine_bricks },
    };
    const jim_module *engine = NULL;
    for (size_t i = 0; i < sizeof engines / sizeof engines[0]; i++) {
        if (strcmp(engines[i].name, engine_name) == 0) {
            engine = engines[i].engine;
        }
    }
    if (!engine) {
        fprintf(stderr, "unknown engine '%s' (try: sine, gears, toad, collage)\n", engine_name);
        return 2;
    }
    void *state = aligned_alloc(engine->state_align < sizeof(void *) ? sizeof(void *) : engine->state_align,
                                (engine->state_size + 63u) & ~63u);
    if (!state) {
        return 1;
    }

    /* INDEX=VALUE after the engine: a parameter set at the first frame, before the scenario's events
     * (jimos-render chords out.wav gears 4=30000: gears' grind at 30000). */
    static jim_event events[1024];
    size_t count = 0;
    for (int a = 4; a < argc && count < 16; a++) {
        unsigned index;
        int value;
        if (sscanf(argv[a], "%u=%d", &index, &value) != 2 || index >= JIM_PARAM_COUNT || value < 0 || value > 32767) {
            fprintf(stderr, "a parameter is INDEX=VALUE: 0-%u, 0-32767 (got '%s')\n", JIM_PARAM_COUNT - 1u, argv[a]);
            return 2;
        }
        events[count++] = (jim_event){ .frame = 0, .type = JIM_EVENT_PARAM, .param = (uint8_t)index, .value = (q15)value };
    }
    if (count + scenario->event_count > sizeof events / sizeof events[0]) {
        fprintf(stderr, "too many events\n");
        return 2;
    }
    for (size_t e = 0; e < scenario->event_count; e++) {
        events[count++] = scenario->events[e];
    }
    jim_runner runner;
    jim_runner_status status = jim_runner_init(&runner, engine, state, engine->state_size, BLOCK, events, count);
    if (status != JIM_RUNNER_OK) {
        fprintf(stderr, "runner init failed: %d\n", (int)status);
        return 1;
    }

    jim_wav *wav = jim_wav_open(out_path, JIM_SAMPLE_RATE);
    if (!wav) {
        perror(out_path);
        return 1;
    }
    q31 left[BLOCK], right[BLOCK];
    for (uint32_t done = 0; done < scenario->frames; done += BLOCK) {
        jim_runner_render(&runner, left, right, BLOCK);
        jim_wav_write(wav, left, right, BLOCK);
    }
    int failed = jim_wav_close(wav);
    free(state);
    if (failed) {
        perror(out_path);
        return 1;
    }
    printf("%s: %s via %s, %.2f s\n", out_path, engine->name, scenario->name,
           (double)scenario->frames / JIM_SAMPLE_RATE);
    return 0;
}
