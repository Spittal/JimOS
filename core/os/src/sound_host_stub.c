/*
 * A stand-in for sound_host.h until the Platform lane builds the real ones in audio.c (docs/plans/m5-presets.md,
 * needs 3-6). The simulator only: it relies on the simulator's audio running in the same thread as the shell, so a
 * module's state may be changed between jim_os_set_module and the next block, which the unit's audio interrupt would
 * race. Elsewhere jim_os_set_source and jim_os_insert_loaded refuse. Delete this file when audio.c has them.
 */
#include "audio.h"
#include "jim/hal.h"
#include "sound.h"
#include "sound_host.h"

#define INSTRUMENTS 8u

static const jim_module *instruments[2][INSTRUMENTS] JIM_OS_SLOW; /* each written before the count covers it */
static unsigned instrument_count[2];

JIM_COLD static int channel_index(jim_unit channel)
{
    return channel == JIM_UNIT_SYNTH ? 0 : channel == JIM_UNIT_DRUM ? 1 : -1;
}

JIM_COLD int jim_os_instrument_add(jim_unit channel, const jim_module *module)
{
    const int c = channel_index(channel);
    if (c < 0 || !module || module->kind != JIM_MODULE_SYNTH || instrument_count[c] >= INSTRUMENTS) {
        return -1;
    }
    instruments[c][instrument_count[c]++] = module;
    return 0;
}

JIM_COLD unsigned jim_os_instruments(jim_unit channel, const jim_module *const **list)
{
    const int c = channel_index(channel);
    *list = c < 0 ? 0 : instruments[c];
    return c < 0 ? 0u : instrument_count[c];
}

JIM_COLD const void *jim_os_slot_bulk(jim_unit unit, unsigned place, uint32_t *bytes)
{
    (void)unit, (void)place;
    *bytes = 0; /* the stand-in gives no source bulk */
    return 0;
}

JIM_COLD void jim_os_set_values(jim_unit unit, unsigned place, const int16_t values[JIM_PARAM_COUNT])
{
    const jim_module *m = jim_os_slot_module(unit, place);
    uint8_t *shown = jim_audio_values(unit, place);
    if (!m || !shown || !values) {
        return;
    }
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        if (values[p] < 0 || !m->params[p].name || (m->endless & (1u << p))) {
            continue;
        }
        const int v = (values[p] * JIM_OS_VALUE_MAX + Q15_MAX / 2) / Q15_MAX;
        shown[p] = (uint8_t)(v > JIM_OS_VALUE_MAX ? JIM_OS_VALUE_MAX : v);
        const jim_event ev = { 0, JIM_EVENT_PARAM, 0, 0, (uint8_t)p, (q15)(shown[p] * Q15_MAX / JIM_OS_VALUE_MAX) };
        jim_audio_send_to(unit, place, &ev);
    }
}

#if JIM_SOUND_STUB_MEMORY
/* Two buffers a channel, used in turn: the one the audio path plays is never the one re-initialised. */
#define STUB_STATE 16384u
static uint64_t memory[2][2][STUB_STATE / 8u];
static unsigned turn[2];

/* The module's initial values, where a sound gives none. */
JIM_COLD static void send_all(jim_unit unit, unsigned place, const jim_module *m, const int16_t *values)
{
    int16_t v[JIM_PARAM_COUNT];
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        v[p] = values && values[p] >= 0 ? values[p] : (int16_t)m->params[p].initial;
    }
    jim_os_set_values(unit, place, v);
}

JIM_COLD int jim_os_set_source(jim_unit channel, const jim_module *module, const int16_t *values, const void *state,
                               uint32_t state_bytes, uint16_t version, const char *sample)
{
    (void)sample; /* the stand-in has no bulk to fill */
    const int c = channel_index(channel);
    if (c < 0 || !module || module->state_size > STUB_STATE || module->bulk_size) {
        jim_hal_log(JIM_LOG_ERROR, "sound", "refused: the stand-in can't hold this source");
        return -1;
    }
    turn[c] ^= 1u;
    void *s = memory[c][turn[c]];
    jim_os_set_module(c == 0 ? JIM_SLOT_SYNTH : JIM_SLOT_DRUM, module, s, STUB_STATE, 0, 0);
    if (jim_os_slot_module(channel, 0) != module) {
        return -1;
    }
    if (state_bytes && module->load && module->load(s, state, state_bytes, version) != 0) {
        jim_hal_log(JIM_LOG_WARN, "sound", "its state was refused: values only");
    }
    send_all(channel, 0, module, values);
    return 0;
}

JIM_COLD int jim_os_insert_loaded(jim_unit unit, unsigned place, const jim_module *module, const int16_t *values,
                                  const void *state, uint32_t state_bytes, uint16_t version, const char *sample)
{
    (void)sample;
    if (jim_os_insert(unit, place, module) != 0) {
        return -1;
    }
    void *s = jim_audio_slot_state_idle(unit, place);
    if (s && state_bytes && module->load && module->load(s, state, state_bytes, version) != 0) {
        jim_hal_log(JIM_LOG_WARN, "sound", "an effect's state was refused: values only");
    }
    send_all(unit, place, module, values);
    return 0;
}
#else
JIM_COLD int jim_os_set_source(jim_unit channel, const jim_module *module, const int16_t *values, const void *state,
                               uint32_t state_bytes, uint16_t version, const char *sample)
{
    (void)channel, (void)module, (void)values, (void)state, (void)state_bytes, (void)version, (void)sample;
    jim_hal_log(JIM_LOG_ERROR, "sound", "refused: changing a source needs the core's support (not built yet)");
    return -1;
}

JIM_COLD int jim_os_insert_loaded(jim_unit unit, unsigned place, const jim_module *module, const int16_t *values,
                                  const void *state, uint32_t state_bytes, uint16_t version, const char *sample)
{
    (void)unit, (void)place, (void)module, (void)values, (void)state, (void)state_bytes, (void)version, (void)sample;
    return -1;
}
#endif
