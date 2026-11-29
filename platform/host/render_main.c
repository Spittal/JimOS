/*
 * jimos-render: render an engine through a scenario to a WAV file.
 *
 *   jimos-render [scenario] [out.wav] [engine]   defaults: chords, jimos.wav, sine
 *
 * The audio is bit-identical to what the Blackfin build computes.
 */
#include <stdio.h>
#include <stdlib.h>

#include <string.h>

#include "jim/engines/sine.h"
#include "jim/engines/sub.h"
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

    static const struct { const char *name; const jim_engine *engine; } engines[] = {
        { "sine", &jim_engine_sine }, { "sub", &jim_engine_sub }, { "sub-blep4", &jim_engine_sub_blep4 },
    };
    const jim_engine *engine = NULL;
    for (size_t i = 0; i < sizeof engines / sizeof engines[0]; i++) {
        if (strcmp(engines[i].name, engine_name) == 0) {
            engine = engines[i].engine;
        }
    }
    if (!engine) {
        fprintf(stderr, "unknown engine '%s' (try: sine, sub, sub-blep4)\n", engine_name);
        return 2;
    }
    void *state = aligned_alloc(engine->state_align < sizeof(void *) ? sizeof(void *) : engine->state_align,
                                (engine->state_size + 63u) & ~63u);
    if (!state) {
        return 1;
    }

    jim_runner runner;
    jim_runner_status status = jim_runner_init(&runner, engine, state, engine->state_size, BLOCK,
                                               scenario->events, scenario->event_count);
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
