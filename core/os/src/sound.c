/*
 * Sounds and the JimOS sound file (sound.h; docs/plans/m5-presets.md). Main loop only: JIM_COLD throughout, so on the
 * unit it runs from SDRAM through the instruction cache (E95).
 */
#include "sound.h"

#include "audio.h"
#include "modules.h"
#include "state.h" /* E335: the expression's settings at their start */
#include "jim/hal.h"
#include "jim/store.h"

static const uint8_t magic[4] = { 'J', 'S', 'N', 'D' };
#define HEADER 16u
#define VOI2_END 16u /* VOIC holds the expression's settings 0..7, VOI2 8..15, VOI3 the rest (E314) */

JIM_COLD uint32_t jim_sound_crc32(const uint8_t *p, uint32_t bytes)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < bytes; i++) {
        crc ^= p[i];
        for (int b = 0; b < 8; b++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

/* ---- writing ---- */

typedef struct {
    uint8_t *p;
    uint32_t at, max;
    int failed;
} writer;

JIM_COLD static void put8(writer *w, uint32_t v)
{
    if (w->at >= w->max) {
        w->failed = 1;
        return;
    }
    w->p[w->at++] = (uint8_t)v;
}

JIM_COLD static void put16(writer *w, uint32_t v)
{
    put8(w, v);
    put8(w, v >> 8);
}

JIM_COLD static void put32(writer *w, uint32_t v)
{
    put16(w, v);
    put16(w, v >> 16);
}

JIM_COLD static void put_bytes(writer *w, const void *src, uint32_t n)
{
    const uint8_t *s = src;
    for (uint32_t i = 0; i < n; i++) {
        put8(w, s[i]);
    }
}

JIM_COLD static void patch32(writer *w, uint32_t at, uint32_t v)
{
    if (at + 4u <= w->max) {
        w->p[at] = (uint8_t)v;
        w->p[at + 1u] = (uint8_t)(v >> 8);
        w->p[at + 2u] = (uint8_t)(v >> 16);
        w->p[at + 3u] = (uint8_t)(v >> 24);
    }
}

/* Starts a chunk: returns where its length goes. */
JIM_COLD static uint32_t chunk_begin(writer *w, const char *tag)
{
    put_bytes(w, tag, 4);
    const uint32_t at = w->at;
    put32(w, 0);
    return at;
}

JIM_COLD static void chunk_end(writer *w, uint32_t length_at)
{
    patch32(w, length_at, w->at - length_at - 4u);
    while (w->at & 3u) {
        put8(w, 0);
    }
}

JIM_COLD static uint32_t length_of(const char *s, uint32_t max)
{
    uint32_t n = 0;
    while (n < max && s[n]) {
        n++;
    }
    return n;
}

JIM_COLD static int printable(const char *s, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++) {
        if ((uint8_t)s[i] < 0x20u || (uint8_t)s[i] > 0x7Eu) {
            return 0;
        }
    }
    return 1;
}

JIM_COLD int32_t jim_sound_encode(const jim_sound *sound, uint8_t *out, uint32_t max)
{
    const uint32_t name = length_of(sound->name, sizeof sound->name);
    if (!name || name > JIM_NAME_MAX || !printable(sound->name, name) || !sound->count ||
        sound->count > JIM_SOUND_MODULES || sound->channel > JIM_SOUND_DRUM) {
        return -1;
    }
    writer w = { out, 0, max, 0 };
    put_bytes(&w, magic, 4);
    put16(&w, JIM_SOUND_FORMAT);
    put16(&w, 0);
    put32(&w, 0); /* the length and the CRC, once known */
    put32(&w, 0);
    uint32_t at = chunk_begin(&w, "NAME");
    put_bytes(&w, sound->name, name);
    chunk_end(&w, at);
    at = chunk_begin(&w, "CHAN");
    put8(&w, sound->channel);
    chunk_end(&w, at);
    if (sound->mod_count > JIM_MODS_MAX) {
        return -1;
    }
    for (unsigned i = 0; i < sound->count + sound->mod_count; i++) {
        const int is_mod = i >= sound->count;
        const jim_sound_module *m = is_mod ? &sound->mods[i - sound->count] : &sound->modules[i];
        const uint32_t id = length_of(m->id, sizeof m->id), sample = length_of(m->sample, sizeof m->sample);
        if (!id || id >= JIM_SOUND_ID_MAX || sample >= JIM_SAMPLE_NAME_MAX || m->state_bytes > JIM_STATE_MAX ||
            (is_mod ? m->place >= JIM_MODS_MAX : m->place > JIM_CHAIN_MAX || (i == 0) != (m->place == 0))) {
            return -1;
        }
        at = chunk_begin(&w, is_mod ? "MODU" : "MODL");
        put8(&w, m->place);
        put8(&w, id);
        put_bytes(&w, m->id, id);
        put16(&w, m->state_version);
        put8(&w, JIM_PARAM_COUNT);
        for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
            put16(&w, (uint16_t)m->values[p]);
        }
        put8(&w, sample);
        put_bytes(&w, m->sample, sample);
        put32(&w, m->state_bytes);
        put_bytes(&w, m->state, m->state_bytes);
        put8(&w, m->off ? 1u : 0u);
        if (is_mod) {
            put8(&w, (uint8_t)m->target_place);
            put8(&w, (uint8_t)m->target_param);
            put8(&w, (uint8_t)m->target_unit);
        }
        chunk_end(&w, at);
    }
    if (sound->has_voice) {
        at = chunk_begin(&w, "VOIC");
        put8(&w, JIM_PARAM_COUNT);
        for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
            put16(&w, (uint16_t)sound->voice[p]);
        }
        chunk_end(&w, at);
        if (sound->voice_count > JIM_PARAM_COUNT) { /* E293: the settings since (a sound with none: as before) */
            if (sound->voice_count > JIM_EXPRESSION_MAX) {
                return -1;
            }
            const unsigned second = sound->voice_count < VOI2_END ? sound->voice_count : VOI2_END;
            at = chunk_begin(&w, "VOI2");
            put8(&w, (uint8_t)(second - JIM_PARAM_COUNT));
            for (unsigned p = JIM_PARAM_COUNT; p < second; p++) {
                put16(&w, (uint16_t)sound->voice[p]);
            }
            chunk_end(&w, at);
            if (sound->voice_count > VOI2_END) { /* E314: the settings since: a chunk an older JimOS skips */
                at = chunk_begin(&w, "VOI3");
                put8(&w, (uint8_t)(sound->voice_count - VOI2_END));
                for (unsigned p = VOI2_END; p < sound->voice_count; p++) {
                    put16(&w, (uint16_t)sound->voice[p]);
                }
                chunk_end(&w, at);
            }
        }
    }
    if (sound->has_voice && sound->has_curve) { /* E292: the envelope's curve */
        const jim_curve *c = &sound->curve;
        if (!jim_curve_ok(c)) {
            return -1;
        }
        at = chunk_begin(&w, "CURV");
        put8(&w, c->held);
        put8(&w, c->released);
        put8(&w, c->loop);
        for (unsigned i = 0; i < (unsigned)c->held + c->released; i++) {
            put8(&w, c->segment[i].kind);
            put32(&w, (uint32_t)c->segment[i].target);
            put32(&w, (uint32_t)c->segment[i].rate);
        }
        chunk_end(&w, at);
    }
    if (sound->has_voice && sound->has_tuning) {
        if (!jim_tuning_ok(&sound->tuning)) {
            return -1;
        }
        at = chunk_begin(&w, "TUNE");
        for (unsigned i = 0; i < 12u; i++) {
            put16(&w, (uint16_t)sound->tuning.offset[i]);
        }
        put16(&w, (uint16_t)sound->tuning.reference);
        chunk_end(&w, at);
    }
    const uint32_t expression = length_of(sound->expression, sizeof sound->expression);
    if (expression) { /* E335: the expression module, by id */
        if (expression >= JIM_SOUND_ID_MAX) {
            return -1;
        }
        at = chunk_begin(&w, "EXPR");
        put8(&w, expression);
        put_bytes(&w, sound->expression, expression);
        chunk_end(&w, at);
    }
    if (sound->has_drum_env) {
        at = chunk_begin(&w, "DENV");
        put8(&w, 4u);
        for (unsigned p = 0; p < 4u; p++) {
            put16(&w, (uint16_t)sound->drum_env[p]);
        }
        chunk_end(&w, at);
    }
    if (w.failed) {
        return -1;
    }
    patch32(&w, 8, w.at - HEADER);
    patch32(&w, 12, jim_sound_crc32(out + HEADER, w.at - HEADER));
    return (int32_t)w.at;
}

/* ---- reading ---- */

typedef struct {
    const uint8_t *p;
    uint32_t at, end;
    int failed;
} reader;

JIM_COLD static uint32_t get8(reader *r)
{
    if (r->at >= r->end) {
        r->failed = 1;
        return 0;
    }
    return r->p[r->at++];
}

JIM_COLD static uint32_t get16(reader *r)
{
    const uint32_t lo = get8(r);
    return lo | get8(r) << 8;
}

JIM_COLD static uint32_t get32(reader *r)
{
    const uint32_t lo = get16(r);
    return lo | get16(r) << 16;
}

JIM_COLD static void get_bytes(reader *r, void *dst, uint32_t n)
{
    uint8_t *d = dst;
    if (r->at > r->end || n > r->end - r->at) {
        r->failed = 1;
        return;
    }
    for (uint32_t i = 0; i < n; i++) {
        d[i] = r->p[r->at++];
    }
}

JIM_COLD static int read_module(reader *r, jim_sound_module *m, int is_mod)
{
    m->place = (uint8_t)get8(r);
    const uint32_t id = get8(r);
    if (!id || id >= JIM_SOUND_ID_MAX) {
        return -1;
    }
    get_bytes(r, m->id, id);
    m->id[id] = 0;
    m->state_version = (uint16_t)get16(r);
    const uint32_t values = get8(r);
    for (uint32_t p = 0; p < values; p++) {
        const uint32_t v = get16(r);
        if (p < JIM_PARAM_COUNT) {
            m->values[p] = (int16_t)v;
        }
    }
    for (uint32_t p = values; p < JIM_PARAM_COUNT; p++) {
        m->values[p] = JIM_SOUND_NO_VALUE;
    }
    const uint32_t sample = get8(r);
    if (sample >= JIM_SAMPLE_NAME_MAX) {
        return -1;
    }
    get_bytes(r, m->sample, sample);
    m->sample[sample] = 0;
    m->state_bytes = get32(r);
    if (m->state_bytes > JIM_STATE_MAX || m->place > (is_mod ? JIM_MODS_MAX - 1u : JIM_CHAIN_MAX) ||
        !printable(m->id, id) || !printable(m->sample, sample)) {
        return -1;
    }
    get_bytes(r, m->state, m->state_bytes);
    m->off = get8(r) ? 1u : 0u;
    m->target_place = m->target_param = m->target_unit = -1;
    if (is_mod) {
        m->target_place = (int8_t)get8(r);
        m->target_param = (int8_t)get8(r);
        m->target_unit = (int8_t)get8(r);
        if (m->target_place > (int)JIM_CHAIN_MAX || m->target_param >= (int)JIM_PARAM_COUNT ||
            m->target_unit >= (int)JIM_UNITS) {
            return -1;
        }
    }
    return r->failed ? -1 : 0;
}

JIM_COLD int jim_sound_decode(jim_sound *sound, const uint8_t *in, uint32_t bytes)
{
    if (bytes < 4u || in[0] != magic[0] || in[1] != magic[1] || in[2] != magic[2] || in[3] != magic[3]) {
        return JIM_SOUND_NOT_A_SOUND;
    }
    if (bytes < HEADER) {
        return JIM_SOUND_TRUNCATED;
    }
    reader h = { in, 4, HEADER, 0 };
    const uint32_t format = get16(&h);
    (void)get16(&h); /* flags: none yet */
    const uint32_t body = get32(&h), crc = get32(&h);
    if (body > bytes - HEADER) {
        return JIM_SOUND_TRUNCATED;
    }
    if (jim_sound_crc32(in + HEADER, body) != crc) {
        return JIM_SOUND_CORRUPT;
    }
    if (format > JIM_SOUND_FORMAT) {
        return JIM_SOUND_NEWER;
    }
    sound->name[0] = 0;
    sound->channel = 0xFF;
    sound->count = 0;
    sound->has_voice = 0;
    sound->voice_count = 0;
    sound->has_curve = 0;
    sound->has_tuning = 0;
    sound->has_drum_env = 0;
    sound->expression[0] = 0;
    sound->mod_count = 0;
    uint32_t at = HEADER;
    const uint32_t end = HEADER + body;
    while (at < end) {
        if (end - at < 8u) {
            return JIM_SOUND_MALFORMED;
        }
        reader c = { in, at + 4u, at + 8u, 0 };
        const uint32_t length = get32(&c);
        if (length > end - at - 8u) {
            return JIM_SOUND_MALFORMED;
        }
        const uint8_t *tag = in + at;
        reader r = { in, at + 8u, at + 8u + length, 0 };
        if (tag[0] == 'N' && tag[1] == 'A' && tag[2] == 'M' && tag[3] == 'E') {
            if (!length || length > JIM_NAME_MAX) {
                return JIM_SOUND_MALFORMED;
            }
            get_bytes(&r, sound->name, length);
            sound->name[length] = 0;
            if (!printable(sound->name, length)) {
                return JIM_SOUND_MALFORMED;
            }
        } else if (tag[0] == 'C' && tag[1] == 'H' && tag[2] == 'A' && tag[3] == 'N') {
            sound->channel = (uint8_t)get8(&r);
        } else if (tag[0] == 'M' && tag[1] == 'O' && tag[2] == 'D' && tag[3] == 'L') {
            if (sound->count >= JIM_SOUND_MODULES || read_module(&r, &sound->modules[sound->count], 0) != 0) {
                return JIM_SOUND_MALFORMED;
            }
            sound->count++;
        } else if (tag[0] == 'M' && tag[1] == 'O' && tag[2] == 'D' && tag[3] == 'U') {
            if (sound->mod_count >= JIM_MODS_MAX || read_module(&r, &sound->mods[sound->mod_count], 1) != 0) {
                return JIM_SOUND_MALFORMED;
            }
            sound->mod_count++;
        } else if (tag[0] == 'V' && tag[1] == 'O' && tag[2] == 'I' && tag[3] == 'C') {
            if (get8(&r) != JIM_PARAM_COUNT) {
                return JIM_SOUND_MALFORMED;
            }
            for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
                sound->voice[p] = (int16_t)get16(&r);
            }
            sound->has_voice = 1;
            sound->voice_count = sound->voice_count > JIM_PARAM_COUNT ? sound->voice_count : JIM_PARAM_COUNT;
        } else if (tag[0] == 'V' && tag[1] == 'O' && tag[2] == 'I' && tag[3] == '2') {
            const uint32_t more = get8(&r);
            if (more < 1u || more > VOI2_END - JIM_PARAM_COUNT) {
                return JIM_SOUND_MALFORMED;
            }
            for (unsigned p = 0; p < more; p++) {
                sound->voice[JIM_PARAM_COUNT + p] = (int16_t)get16(&r);
            }
            sound->voice_count = (uint8_t)(JIM_PARAM_COUNT + more);
        } else if (tag[0] == 'V' && tag[1] == 'O' && tag[2] == 'I' && tag[3] == '3') {
            const uint32_t more = get8(&r); /* E314: after a whole VOI2 */
            if (more < 1u || more > JIM_EXPRESSION_MAX - VOI2_END || sound->voice_count != VOI2_END) {
                return JIM_SOUND_MALFORMED;
            }
            for (unsigned p = 0; p < more; p++) {
                sound->voice[VOI2_END + p] = (int16_t)get16(&r);
            }
            sound->voice_count = (uint8_t)(VOI2_END + more);
        } else if (tag[0] == 'C' && tag[1] == 'U' && tag[2] == 'R' && tag[3] == 'V') {
            jim_curve *curve = &sound->curve;
            *curve = (jim_curve){ 0 };
            curve->held = (uint8_t)get8(&r);
            curve->released = (uint8_t)get8(&r);
            curve->loop = (uint8_t)get8(&r);
            const unsigned used = (unsigned)curve->held + curve->released;
            for (unsigned i = 0; i < used && i < JIM_CURVE_SEGMENTS; i++) {
                curve->segment[i].kind = (uint8_t)get8(&r);
                curve->segment[i].target = (q31)get32(&r);
                curve->segment[i].rate = (q31)get32(&r);
            }
            if (r.failed || !jim_curve_ok(curve)) {
                return JIM_SOUND_MALFORMED;
            }
            sound->has_curve = 1;
        } else if (tag[0] == 'T' && tag[1] == 'U' && tag[2] == 'N' && tag[3] == 'E') {
            sound->tuning.zero = 0;
            for (unsigned i = 0; i < 12u; i++) {
                sound->tuning.offset[i] = (int16_t)get16(&r);
            }
            sound->tuning.reference = (int16_t)get16(&r);
            if (r.failed || !jim_tuning_ok(&sound->tuning)) {
                return JIM_SOUND_MALFORMED;
            }
            sound->has_tuning = 1;
        } else if (tag[0] == 'D' && tag[1] == 'E' && tag[2] == 'N' && tag[3] == 'V') {
            if (get8(&r) != 4u) {
                return JIM_SOUND_MALFORMED;
            }
            for (unsigned p = 0; p < 4u; p++) {
                sound->drum_env[p] = (int16_t)get16(&r);
            }
            sound->has_drum_env = 1;
        } else if (tag[0] == 'E' && tag[1] == 'X' && tag[2] == 'P' && tag[3] == 'R') {
            const uint32_t id = get8(&r); /* E335: the expression module's id */
            if (!id || id >= JIM_SOUND_ID_MAX) {
                return JIM_SOUND_MALFORMED;
            }
            get_bytes(&r, sound->expression, id);
            sound->expression[id] = 0;
        } /* any other chunk: from a newer JimOS, skipped */
        if (r.failed) {
            return JIM_SOUND_MALFORMED;
        }
        at += 8u + ((length + 3u) & ~3u);
    }
    if (!sound->name[0] || sound->channel > JIM_SOUND_DRUM || !sound->count || sound->modules[0].place != 0) {
        return JIM_SOUND_MALFORMED;
    }
    for (unsigned i = 1; i < sound->count; i++) {
        if (sound->modules[i].place == 0) {
            return JIM_SOUND_MALFORMED;
        }
    }
    return JIM_SOUND_OK;
}

/* ---- sounds and the live channel ---- */

JIM_COLD static void copy_id(char *out, const char *id)
{
    jim_str_copy(out, (int)JIM_SOUND_ID_MAX, id ? id : "");
}

/* The q15 values a preset gives, or the module's initial ones; JIM_SOUND_NO_VALUE where the host keeps none. */
JIM_COLD static void values_of(const jim_module *m, const q15 *given, int16_t *out)
{
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        const int kept = m->params[p].name && !(m->endless & (1u << p));
        out[p] = kept ? (int16_t)(given ? given[p] : m->params[p].initial) : (int16_t)JIM_SOUND_NO_VALUE;
    }
}

JIM_COLD void jim_sound_from_preset(jim_sound *sound, uint8_t channel, const jim_module *module,
                                    const jim_module_preset *preset)
{
    jim_str_copy(sound->name, (int)sizeof sound->name, preset ? preset->name : "init");
    sound->channel = channel;
    sound->count = 1;
    /* E335 (the owner, 2026-12-10: a preset holds the expression, loaded whole): an instrument that plays by the
     * channel's expression gets its settings at their start, the curve the classic one of them, equal temperament
     * (E292); one that doesn't leaves the channel's as they are. No expression module named: the channel's kept. */
    const int styled = (jim_os_module_capabilities(module) & JIM_MODFILE_CAP_EXPRESSION) != 0;
    sound->has_voice = (uint8_t)(styled && channel == JIM_SOUND_SYNTH);
    sound->voice_count = sound->has_voice ? JIM_EXPRESSION_SYNTH_SETTINGS : 0u;
    for (unsigned p = 0; p < JIM_EXPRESSION_MAX; p++) {
        sound->voice[p] = p < sound->voice_count ? jim_state_style_initial(0, p) : 0;
    }
    sound->has_curve = sound->has_tuning = 0;
    sound->has_drum_env = (uint8_t)(styled && channel == JIM_SOUND_DRUM);
    for (unsigned p = 0; p < 4u; p++) {
        sound->drum_env[p] = sound->has_drum_env ? jim_state_style_initial(1, p) : 0;
    }
    sound->expression[0] = 0;
    sound->mod_count = 0;
    jim_sound_module *m = &sound->modules[0];
    m->place = 0;
    copy_id(m->id, module->id);
    m->state_version = module->state_version;
    values_of(module, preset ? preset->values : 0, m->values);
    m->sample[0] = 0;
    m->state_bytes = 0;
    m->off = 0;
    m->target_place = m->target_param = m->target_unit = -1;
    if (preset && preset->state && preset->state_bytes <= JIM_STATE_MAX) {
        const uint8_t *s = preset->state;
        for (uint32_t i = 0; i < preset->state_bytes; i++) {
            m->state[i] = s[i];
        }
        m->state_bytes = preset->state_bytes;
    }
}

/* The sample a place's module holds (bulk_used() > 0), named in `out` ("": none). The host knows the library sample it
 * was loaded with and whether its bulk has changed since (a recording, ADR 0009): only then is a new sample written to
 * the library (modules never see files), so switching sounds doesn't fill the library with copies. */
JIM_COLD static void sample_of(jim_unit channel, unsigned place, const jim_module *mod, const void *state, char *out)
{
    out[0] = 0;
    uint32_t bytes = 0;
    const void *bulk = mod->bulk_used && state ? jim_os_slot_bulk(channel, place, &bytes) : 0;
    const uint32_t used = bulk ? jim_module_call_bulk_used(mod, state) : 0u;
    if (!used || used > bytes) {
        return;
    }
    if (jim_os_slot_sample_changed(channel, place)) {
        if (jim_samples_add(bulk, used, out, JIM_SAMPLE_NAME_MAX) != 0) {
            out[0] = 0;
            jim_hal_log(JIM_LOG_WARN, "sound", "its sample couldn't be saved: the sound is kept without it");
            return;
        }
        jim_os_slot_sample_saved(channel, place, out);
        return;
    }
    const char *name = jim_os_slot_sample(channel, place);
    jim_str_copy(out, (int)JIM_SAMPLE_NAME_MAX, name ? name : "");
}

/* A place's module into `m`: its id, values, state, sample and whether the player turned it off. */
JIM_COLD void jim_sound_capture_place(jim_unit channel, unsigned place, const jim_module *mod, jim_sound_module *m)
{
    copy_id(m->id, mod->id);
    m->state_version = mod->state_version;
    const uint16_t *v = jim_audio_values(channel, place);
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        const int kept = v && mod->params[p].name && !(mod->endless & (1u << p));
        m->values[p] = kept ? (int16_t)((v[p] * Q15_MAX + JIM_OS_VALUE_MAX / 2) / JIM_OS_VALUE_MAX)
                            : (int16_t)JIM_SOUND_NO_VALUE;
    }
    const void *state = jim_audio_slot_state(channel, place);
    sample_of(channel, place, mod, state, m->sample);
    m->state_bytes = mod->save && state ? jim_module_call_save(mod, state, m->state, JIM_STATE_MAX) : 0u;
    m->state_bytes = m->state_bytes > JIM_STATE_MAX ? 0u : m->state_bytes;
    m->off = place > 0 && jim_os_is_off(channel, place) ? 1u : 0u;
    m->target_place = m->target_param = m->target_unit = -1;
}

JIM_COLD void jim_sound_capture_chain(jim_unit unit, jim_sound *sound)
{
    const unsigned first = sound->count; /* the sound's place of the chain's place p: p - 1 + first */
    const unsigned length = jim_os_chain_length(unit);
    for (unsigned place = 1; place <= length && sound->count < JIM_SOUND_MODULES; place++) {
        const jim_module *mod = jim_os_slot_module(unit, place);
        if (!mod) {
            continue;
        }
        jim_sound_module *m = &sound->modules[sound->count++];
        m->place = (uint8_t)(place - 1u + first);
        jim_sound_capture_place(unit, place, mod, m);
    }
    sound->mod_count = 0;
    uint8_t order[JIM_MODS_MAX];
    jim_os_mod_order(unit, order, 0);
    for (unsigned o = 0; o < JIM_MODS_MAX; o++) { /* the modulators, in their list's order */
        const unsigned k = order[o], place = JIM_MOD_PLACE + k;
        const jim_module *mod = k < JIM_MODS_MAX ? jim_os_slot_module(unit, place) : 0;
        if (!mod) {
            continue;
        }
        jim_sound_module *m = &sound->mods[sound->mod_count];
        m->place = sound->mod_count++;
        jim_sound_capture_place(unit, place, mod, m);
        jim_unit target;
        unsigned at;
        int param;
        if (jim_os_route_of(unit, k, &target, &at, &param) != 0 || param < 0) {
            continue;
        }
        if (target == unit && at <= length && (at > 0 || first == 1u)) {
            m->target_place = (int8_t)(at == 0 ? 0 : at - 1u + first); /* in this sound */
            m->target_param = (int8_t)param;
        } else if (target != unit && at <= JIM_CHAIN_MAX) {
            m->target_unit = (int8_t)target; /* another unit's place, as it is (the master's modulators) */
            m->target_place = (int8_t)at;
            m->target_param = (int8_t)param;
        }
    }
}

JIM_COLD int jim_sound_capture(jim_unit channel, jim_sound *sound)
{
    const jim_module *source = jim_os_slot_module(channel, 0);
    if (!source) {
        return -1;
    }
    jim_str_copy(sound->name, (int)sizeof sound->name, source->name);
    sound->channel = channel == JIM_UNIT_DRUM ? JIM_SOUND_DRUM : JIM_SOUND_SYNTH;
    sound->count = 1;
    /* E283: the channel's expression (T2), kept with the sound of an instrument that plays by it */
    const int styled = (jim_os_module_capabilities(source) & JIM_MODFILE_CAP_EXPRESSION) != 0;
    sound->has_voice = (uint8_t)(channel == JIM_UNIT_SYNTH && styled);
    sound->voice_count = sound->has_voice ? JIM_EXPRESSION_SYNTH_SETTINGS : 0u;
    sound->has_curve = sound->has_tuning = sound->has_voice; /* E292: its curve and tuning with it */
    if (sound->has_voice) {
        jim_os_voice_bank(channel, sound->voice, &sound->curve, &sound->tuning);
    }
    /* E163: drum mode's T2, kept with the sound */
    sound->has_drum_env = (uint8_t)(channel == JIM_UNIT_DRUM && styled);
    if (sound->has_drum_env) {
        jim_os_drum_env(sound->drum_env);
    }
    /* E335: and its expression module, by id (the settings and shapes are read its way) */
    const jim_module *expression = styled ? jim_os_slot_module(channel, JIM_STYLE_PLACE) : 0;
    copy_id(sound->expression, expression ? expression->id : 0);
    sound->modules[0].place = 0;
    jim_sound_capture_place(channel, 0, source, &sound->modules[0]);
    jim_sound_capture_chain(channel, sound);
    return 0;
}

JIM_COLD static int same_id(const char *a, const char *b)
{
    for (unsigned i = 0; i < JIM_SOUND_ID_MAX; i++) {
        if (a[i] != b[i]) {
            return 0;
        }
        if (!a[i]) {
            return 1;
        }
    }
    return 1;
}

JIM_COLD static const jim_module *find(const jim_module *const *list, unsigned n, const char *id)
{
    for (unsigned i = 0; i < n; i++) {
        if (list[i]->id && same_id(list[i]->id, id)) {
            return list[i];
        }
    }
    return 0;
}

JIM_COLD void jim_sound_apply_chain(jim_unit unit, const jim_sound *sound, unsigned first)
{
    while (jim_os_chain_length(unit)) {
        jim_os_remove(unit, jim_os_chain_length(unit));
    }
    for (unsigned k = 0; k < JIM_MODS_MAX; k++) {
        if (jim_os_slot_module(unit, JIM_MOD_PLACE + k)) {
            jim_os_put(unit, JIM_MOD_PLACE + k, 0);
        }
    }
    int8_t now_at[JIM_SOUND_MODULES]; /* each of the sound's places, where it is now (left out: -1) */
    for (unsigned p = 0; p < JIM_SOUND_MODULES; p++) {
        now_at[p] = (int8_t)(p == 0 && first == 1u ? 0 : -1); /* a channel's source stays its place 0 */
    }
    const jim_module *const *effects;
    const unsigned count = jim_audio_catalogue(&effects);
    for (unsigned i = first; i < sound->count; i++) {
        const jim_sound_module *m = &sound->modules[i];
        const jim_module *e = find(effects, count, m->id);
        if (!e) {
            jim_modules_missing("an effect", m->id);
            continue;
        }
        const unsigned place = jim_os_chain_length(unit) + 1u;
        if (jim_os_insert_loaded(unit, place, e, m->values, m->state, m->state_bytes, m->state_version, m->sample) ==
            0) {
            if (m->place < JIM_SOUND_MODULES) {
                now_at[m->place] = (int8_t)place;
            }
            if (m->off) {
                jim_os_set_off(unit, place, 1);
            }
        }
    }
    const jim_module *mods[16];
    const unsigned mod_kinds = jim_audio_catalogue_of(JIM_MODULE_MODULATOR, mods, 16u);
    uint8_t order[JIM_MODS_MAX];
    unsigned placed = 0;
    for (unsigned i = 0; i < sound->mod_count && i < JIM_MODS_MAX; i++) {
        const jim_sound_module *m = &sound->mods[i];
        const jim_module *e = find(mods, mod_kinds, m->id);
        if (!e) {
            jim_modules_missing("a modulator", m->id);
            continue;
        }
        const unsigned k = placed, place = JIM_MOD_PLACE + k;
        if (jim_os_put_loaded(unit, place, e, m->values, m->state, m->state_bytes, m->state_version) != 0) {
            continue;
        }
        order[placed++] = (uint8_t)k;
        if (m->off) {
            jim_os_set_off(unit, place, 1);
        }
        if (m->target_param < 0 || m->target_place < 0) {
            continue;
        }
        if (m->target_unit >= 0) { /* another unit's place, as it was */
            jim_os_route(unit, k, (jim_unit)m->target_unit, (unsigned)m->target_place, m->target_param);
        } else if ((unsigned)m->target_place < JIM_SOUND_MODULES && now_at[m->target_place] >= 0) {
            jim_os_route(unit, k, unit, (unsigned)now_at[m->target_place], m->target_param);
        }
    }
    for (unsigned k = placed; k < JIM_MODS_MAX; k++) { /* the empty ones after, as the list keeps them */
        order[k] = (uint8_t)k;
    }
    jim_os_mod_order(unit, order, 1);
}

JIM_COLD int jim_sound_apply(jim_unit channel, const jim_sound *sound, int exact)
{
    const jim_module *const *list;
    const unsigned n = jim_os_instruments(channel, &list);
    const jim_sound_module *src = &sound->modules[0];
    const jim_module *source = sound->count ? find(list, n, src->id) : 0;
    if (!source) {
        jim_modules_missing("its source", sound->count ? src->id : "none");
        return -1;
    }
    if (jim_os_set_source(channel, source, src->values, src->state, src->state_bytes, src->state_version,
                          src->sample) != 0) {
        return -1;
    }
    if (sound->expression[0]) { /* E335: the expression module it was made with, if installed (else the channel's) */
        const jim_module *styles[16];
        const unsigned k = jim_audio_catalogue_of(channel == JIM_UNIT_DRUM ? JIM_MODULE_DRUM_EXPRESSION
                                                                           : JIM_MODULE_SYNTH_EXPRESSION,
                                                  styles, 16u);
        const jim_module *style = find(styles, k, sound->expression);
        if (!style) {
            jim_modules_missing("its expression", sound->expression);
        } else if (style != jim_os_slot_module(channel, JIM_STYLE_PLACE)) {
            (void)jim_os_put(channel, JIM_STYLE_PLACE, style);
        }
    }
    if (sound->has_voice && channel == JIM_UNIT_SYNTH) {
        /* E283: asked of the core's expression, whole (os.c). E292: with its curve and tuning; a sound from before
         * has neither: the classic curve of its four values, equal temperament, the settings since at their start */
        jim_os_set_voice_bank(channel, sound->voice, sound->voice_count, sound->has_curve ? &sound->curve : 0,
                              sound->has_tuning ? &sound->tuning : 0);
    }
    if (sound->has_drum_env && channel == JIM_UNIT_DRUM) {
        jim_os_set_drum_env(sound->drum_env); /* E163: likewise */
    }
    if (sound->count < 2u && !sound->mod_count && !exact) {
        return 0; /* a sound without effects or modulators (every factory preset) keeps the channel's (m5-presets.md) */
    }
    jim_sound_apply_chain(channel, sound, 1u);
    return 0;
}
