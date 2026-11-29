/*
 * jimos-render: render an engine through a scenario to a WAV file.
 *
 *   jimos-render [scenario] [out.wav]      defaults: chords, jimos.wav
 *
 * The audio is bit-identical to what the Blackfin build computes.
 */
#include <stdio.h>
#include <stdlib.h>

#include "jim/engines/sine.h"
#include "jim/runtime/runner.h"
#include "jim/scenarios.h"
#include "wav.h"

#define BLOCK 32u

int main(int argc, char **argv)
{
    const char *scenario_name = argc > 1 ? argv[1] : "chords";
    const char *out_path = argc > 2 ? argv[2] : "jimos.wav";

    const jim_scenario *scenario = jim_scenario_find(scenario_name);
    if (!scenario) {
        fprintf(stderr, "unknown scenario '%s' (try: chords, stress16)\n", scenario_name);
        return 2;
    }

    const jim_engine *engine = &jim_engine_sine;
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
