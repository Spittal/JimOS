/*
 * Cycle benchmark for effect modules (M4.3; and the input modules, E212), in the Blackfin simulator: the effect alone,
 * processing a 32-frame block of a full-scale stereo input in place, as a slot would.
 *
 * The input is fixed before timing, so only the effect is measured. The mean is of settled blocks (the controls
 * done gliding); the worst counts the glide too (the EQ redesigns its moving bands then). Simulator cycles are an instruction-level
 * estimate with no cache, SDRAM or stall model (docs/architecture.md, "What simulator cycle counts mean").
 */
#include "jim/engines/drive.h"
#include "jim/engines/eq.h"
#include "jim/engines/delay.h"
#include "jim/engines/reverb.h"
#include "jim/engines/fwfft.h"
#include "jim/engines/moon.h"
#include "jim/engines/lfo.h"
#include "jim/engines/opto.h"
#include "jim/engines/filter.h"
#include "jim/engines/chef.h"
#include "jim/engines/halo.h"
#include "jim/engines/input_mic.h"
#include "jim/engines/input_radio.h"
#include "jim/engines/volume.h"
#include "jim/dsp/osc_sine.h"
#include "jim/platform/sim.h"

#define BLOCK 32u
#define CORE_HZ 400000000u
#define BUDGET_PER_BLOCK ((uint32_t)(((uint64_t)CORE_HZ * BLOCK) / JIM_SAMPLE_RATE))
#define GLIDE_BLOCKS 100u /* first, untimed for the mean: 3200 frames, longer than any glide (the worst still counts) */
#define BLOCKS 200u

static uint64_t state_memory[256];
static uint64_t bulk_memory[360000u / 8u]; /* the delay's, the reverb's and Halo's lines: SDRAM on the unit, not
                                              * modelled here */
static uint64_t audio_scratch[1024u / 8u];  /* the host's fast scratch (ADR 0009: at least 1 KB) */

/* with_bulk: give the module its bulk and the audio scratch (the drive's and the EQ's figures are without: the EQ's
 * analyser would run). */
static int bench_with(const jim_module *effect, const char *label, const jim_event *events, uint32_t event_count,
                      int with_bulk)
{
    if (effect->state_size > sizeof state_memory) {
        jim_sim_puts("state too large\n");
        return 1;
    }
    for (uint32_t i = 0; i < sizeof state_memory / sizeof state_memory[0]; i++) {
        state_memory[i] = 0;
    }
    jim_module_config config = { .max_frames = BLOCK };
    if (with_bulk) {
        if (effect->bulk_size > sizeof bulk_memory) {
            jim_sim_puts("bulk too large\n");
            return 1;
        }
        for (uint32_t i = 0; i < sizeof bulk_memory / sizeof bulk_memory[0]; i++) {
            bulk_memory[i] = 0;
        }
        config.bulk = bulk_memory;
        config.bulk_bytes = effect->bulk_size;
        config.audio_scratch = audio_scratch;
        config.audio_scratch_bytes = sizeof audio_scratch;
    }
    effect->init(state_memory, &config);
    for (uint32_t i = 0; i < event_count; i++) {
        effect->handle_event(state_memory, &events[i]);
    }
    q31 source_l[BLOCK], source_r[BLOCK], left[BLOCK], right[BLOCK];
    jim_phase phase = 0;
    for (uint32_t n = 0; n < BLOCK; n++) {
        source_l[n] = jim_sine_at(phase);
        source_r[n] = -source_l[n];
        phase += jim_note_to_increment(57);
    }
    uint64_t total = 0;
    uint32_t worst = 0;
    for (uint32_t b = 0; b < GLIDE_BLOCKS + BLOCKS; b++) {
        for (uint32_t n = 0; n < BLOCK; n++) {
            left[n] = source_l[n];
            right[n] = source_r[n];
        }
        uint32_t start = jim_cycles();
        effect->process(state_memory, left, right, left, right, BLOCK);
        uint32_t spent = jim_cycles() - start;
        total += b >= GLIDE_BLOCKS ? spent : 0u;
        worst = spent > worst ? spent : worst;
    }
    uint32_t mean = (uint32_t)(total / BLOCKS);
    uint32_t tenths = (mean * 10u + BLOCK - 1u) / BLOCK; /* per stereo frame, rounded up */
    jim_sim_puts(effect->name);
    jim_sim_puts(" | ");
    jim_sim_puts(label);
    jim_sim_puts(" | cycles/frame ");
    jim_sim_put_u32(tenths / 10u);
    jim_sim_puts(".");
    jim_sim_put_u32(tenths % 10u);
    jim_sim_puts(" | block mean settled ");
    jim_sim_put_u32(mean);
    jim_sim_puts(" worst incl. glide ");
    jim_sim_put_u32(worst);
    jim_sim_puts(" | cpu/1000 ");
    jim_sim_put_u32((uint32_t)((uint64_t)mean * 1000u / BUDGET_PER_BLOCK));
    jim_sim_puts("\n");
    return 0;
}

/* A modulator: cycles a modulate() call of a 32-frame period (the host's, ADR 0009), the mean of 1000. */
static void bench_modulator(const jim_module *m, const char *label, const jim_event *events, uint32_t event_count)
{
    for (uint32_t i = 0; i < sizeof state_memory / sizeof state_memory[0]; i++) {
        state_memory[i] = 0;
    }
    jim_module_config config = { .max_frames = BLOCK };
    m->init(state_memory, &config);
    for (uint32_t i = 0; i < event_count; i++) {
        m->handle_event(state_memory, &events[i]);
    }
    uint32_t start = jim_cycles();
    q15 sum = 0;
    for (uint32_t i = 0; i < 1000u; i++) {
        sum = (q15)(sum + m->modulate(state_memory, BLOCK));
    }
    uint32_t spent = jim_cycles() - start;
    jim_sim_puts(m->name);
    jim_sim_puts(" | ");
    jim_sim_puts(label);
    jim_sim_puts(" | cycles a 32-frame period ");
    jim_sim_put_u32(spent / 1000u);
    jim_sim_puts(sum == 12345 ? " \n" : "\n"); /* the sum keeps the calls */
}

static int bench(const jim_module *effect, const char *label, const jim_event *events, uint32_t event_count)
{
    return bench_with(effect, label, events, event_count, 0);
}

int main(void)
{
    /* The path doesn't branch on the controls, so every setting should cost the same: two, to show it. */
    static const jim_event turned[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_DRIVE_PARAM_DRIVE, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_DRIVE_PARAM_TONE, .value = 0 },
    };
    jim_sim_puts("effects: one 32-frame stereo block in place; budget/block ");
    jim_sim_put_u32(BUDGET_PER_BLOCK);
    jim_sim_puts(" (400 MHz)\n");
    int failed = 0;
    failed |= bench(&jim_engine_drive, "defaults", 0, 0);
    failed |= bench(&jim_engine_drive, "max drive, dark", turned, 2);
    static const jim_event shaped[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_LOW, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_2K, .value = 0 },
    };
    failed |= bench(&jim_engine_eq, "flat", 0, 0);
    failed |= bench(&jim_engine_eq, "two bands moved", shaped, 2);
    static const jim_event all[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_LOW, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_250, .value = 0 },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_700, .value = 24000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_2K, .value = 8000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_5K, .value = 30000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_HIGH, .value = 2000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_EQ_PARAM_MIX, .value = 20000 },
    };
    failed |= bench(&jim_engine_eq, "all six moved, half wet", all, 7);
    /* The delay: its lines in bulk (in the simulator plain memory: the unit's SDRAM costs more, E103). */
    static const jim_event echoing[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_DELAY_PARAM_FEEDBACK, .value = 30000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_DELAY_PARAM_PINGPONG, .value = 20000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_DELAY_PARAM_WOW, .value = 20000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_DELAY_PARAM_MIX, .value = 16000 },
    };
    static const jim_event bending[] = { /* the time gliding all the way, half a frame a frame */
        { .type = JIM_EVENT_PARAM, .param = JIM_DELAY_PARAM_TIME, .value = 0 },
    };
    failed |= bench_with(&jim_engine_delay, "defaults", 0, 0, 1);
    failed |= bench_with(&jim_engine_delay, "ping-pong, wow, high feedback", echoing, 4, 1);
    failed |= bench_with(&jim_engine_delay, "time gliding down", bending, 1, 1);
    /* The reverb: nine lines in bulk, read and written in bursts. */
    static const jim_event resizing[] = { /* every line's length gliding */
        { .type = JIM_EVENT_PARAM, .param = JIM_REVERB_PARAM_SIZE, .value = 0 },
    };
    failed |= bench_with(&jim_engine_reverb, "defaults", 0, 0, 1);
    failed |= bench_with(&jim_engine_reverb, "size gliding", resizing, 1, 1);
    /* FWFFT: a 256-point transform and its inverse every 128 frames, half a hop apart (the worst: a block with the
     * forward one and the bins' work). */
    static const jim_event wild[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_SHIFT, .value = 24000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_GATE, .value = 26384 }, /* peaks */
        { .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_PHASE, .value = 28000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_SCRAMBLE, .value = 20000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_BLUR_CRUSH, .value = 21384 }, /* crush */
    };
    static const jim_event ninefly[] = { /* the nineFly ideas: held bins, band gates, blur */
        { .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_HOLD, .value = 20000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_GATE, .value = 8000 },  /* bands */
        { .type = JIM_EVENT_PARAM, .param = JIM_FWFFT_PARAM_BLUR_CRUSH, .value = 4000 }, /* blur */
    };
    failed |= bench_with(&jim_engine_fwfft, "defaults", 0, 0, 1);
    failed |= bench_with(&jim_engine_fwfft, "shift, gate, whisper, scramble, crush", wild, 5, 1);
    failed |= bench_with(&jim_engine_fwfft, "hold, bands, blur", ninefly, 3, 1);
    /* Moon: a tape in bulk, three heads read in bursts. */
    static const jim_event three_heads[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_MOON_PARAM_HEADS, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_MOON_PARAM_FEEDBACK, .value = 30000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_MOON_PARAM_WOW, .value = Q15_MAX },
    };
    failed |= bench_with(&jim_engine_moon, "defaults (two heads, wow)", 0, 0, 1);
    failed |= bench_with(&jim_engine_moon, "three heads, full wow", three_heads, 3, 1);
    /* Chef: three splits and four clippers a channel; a band off is passed clean (its clipper skipped). */
    static const jim_event all_heat[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_LOW, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_MID, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_HI_MID, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_HIGH, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_TONE, .value = 10000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_MIX, .value = 20000 },
    };
    static const jim_event all_off[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_LOW, .value = 0 },
        { .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_MID, .value = 0 },
        { .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_HI_MID, .value = 0 },
        { .type = JIM_EVENT_PARAM, .param = JIM_CHEF_PARAM_HIGH, .value = 0 },
    };
    failed |= bench(&jim_engine_chef, "defaults", 0, 0);
    failed |= bench(&jim_engine_chef, "all four at full heat", all_heat, 6);
    failed |= bench(&jim_engine_chef, "all four off", all_off, 4);
    /* Halo: thirteen rings in bulk, read and written in bursts; eight drifting lines, interpolated. */
    static const jim_event still[] = { /* no drift: the lines read whole, uninterpolated */
        { .type = JIM_EVENT_PARAM, .param = JIM_HALO_PARAM_MOTION, .value = 0 },
    };
    static const jim_event shimmering[] = { /* the shimmer, and the space gliding all the way */
        { .type = JIM_EVENT_PARAM, .param = JIM_HALO_PARAM_SHIMMER, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_HALO_PARAM_SPACE, .value = 0 },
    };
    failed |= bench_with(&jim_engine_halo, "defaults", 0, 0, 1);
    failed |= bench_with(&jim_engine_halo, "still", still, 1, 1);
    failed |= bench_with(&jim_engine_halo, "shimmer, space gliding", shimmering, 2, 1);
    /* E212: the input modules: the input passed through, the scope fed (the mic's and the radio's paths are the same) */
    failed |= bench(&jim_engine_input_mic, "pass-through, scope", 0, 0);
    failed |= bench(&jim_engine_input_radio, "pass-through, scope", 0, 0);
    /* The LFO: once a period, not per frame. */
    static const jim_event random_shape[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_LFO_PARAM_SHAPE, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_LFO_PARAM_RATE, .value = Q15_MAX },
    };
    /* Opto and the filter (E192): a control step every 16 frames, the rest per frame. */
    static const jim_event squeezing[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_OPTO_PARAM_REDUCTION, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_OPTO_PARAM_MODE, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_OPTO_PARAM_MIX, .value = 16000 },
    };
    failed |= bench(&jim_engine_opto, "defaults", 0, 0);
    failed |= bench(&jim_engine_opto, "limiting hard, half wet", squeezing, 3);
    static const jim_event sweeping[] = {
        { .type = JIM_EVENT_PARAM, .param = JIM_FILTER_PARAM_RESONANCE, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_FILTER_PARAM_MODE, .value = 20000 },
        { .type = JIM_EVENT_PARAM, .param = JIM_FILTER_PARAM_ENVELOPE, .value = Q15_MAX },
        { .type = JIM_EVENT_PARAM, .param = JIM_FILTER_PARAM_DRIVE, .value = Q15_MAX },
    };
    failed |= bench(&jim_engine_filter, "defaults", 0, 0);
    failed |= bench(&jim_engine_filter, "resonant, envelope, driven", sweeping, 4);
    /* Volume (E345): as it starts the sound passes as it came; turned, the width and both gains; the worst counts the
     * glide. */
    static const jim_event leveled[] = {
        { .type = JIM_EVENT_PARAM, .param = VOLUME_PARAM_GAIN, .value = 29490 },    /* 90: +7 dB */
        { .type = JIM_EVENT_PARAM, .param = VOLUME_PARAM_BALANCE, .value = 9830 },  /* 30: left 40 */
        { .type = JIM_EVENT_PARAM, .param = VOLUME_PARAM_WIDTH, .value = 26213 },   /* 80: 160 % */
        { .type = JIM_EVENT_PARAM, .param = VOLUME_PARAM_INVERT, .value = 21844 },  /* the right flipped */
    };
    failed |= bench(&jim_engine_volume, "defaults", 0, 0);
    failed |= bench(&jim_engine_volume, "+7 dB, left 40, 160 %, right flipped", leveled, 4);
    bench_modulator(&jim_engine_lfo, "sine", 0, 0);
    bench_modulator(&jim_engine_lfo, "random, 20 Hz", random_shape, 2);
    return failed;
}
