/* The JimOS sound file (core/os/src/sound.h, docs/plans/m5-presets.md): exact bytes, round trips of every factory
 * preset, and every way a file is refused. */
#include "jim/engines/drumsynth.h"
#include "jim/engines/bricks.h"
#include "jim/engines/gears.h"
#include "jim/hal.h"
#include "jim/os.h"
#include "../core/os/src/sound.h"
#include "../core/os/src/state.h"
#include "support/test.h"

/* ---- the HAL, as little as the core needs ---- */

uint32_t jim_hal_present(void)
{
    return 0;
}

uint32_t jim_hal_refreshes(uint32_t *period_us)
{
    *period_us = 0; /* no refresh to lock to (E179): the core's own frame clock */
    return 0;
}

uint32_t jim_hal_cycles(void)
{
    return 0;
}

uint32_t jim_hal_cycles_hz(void)
{
    return 0;
}

void jim_hal_clear(void *p, uint32_t bytes)
{
    uint8_t *b = p;
    for (uint32_t i = 0; i < bytes; i++) {
        b[i] = 0;
    }
}

int jim_hal_sound_in_select(jim_sound_in source)
{
    (void)source;
    return -1;
}

int jim_hal_usb_out(jim_usb_out what)
{
    (void)what;
    return -1;
}

int jim_hal_battery_low(void)
{
    return 0;
}

/* M7: no accelerometer here */
int jim_hal_radio_tune(uint16_t freq)
{
    (void)freq;
    return -1;
}

int jim_hal_radio_seek(int up)
{
    (void)up;
    return -1;
}

int jim_hal_usb_power(void)
{
    return -1;
}

int jim_hal_clock_set(const jim_hal_datetime *to)
{
    (void)to;
    return JIM_CLOCK_SET_FAILED;
}

int jim_hal_clock(jim_hal_datetime *out)
{
    (void)out;
    return -1;
}

int jim_hal_volume(void)
{
    return -1;
}

int jim_hal_radio_status(uint16_t *freq, uint8_t *rssi, uint8_t *snr, uint8_t *busy)
{
    (void)freq;
    (void)rssi;
    (void)snr;
    (void)busy;
    return -1;
}

int jim_hal_motion(int16_t mg[3])
{
    (void)mg;
    return -1;
}

int jim_hal_jacks(void)
{
    return -1;
}

int jim_hal_speaker(int on)
{
    (void)on;
    return -1;
}

int jim_hal_battery_charging(void)
{
    return -1;
}

int jim_hal_battery_percent(void)
{
    return -1;
}

int jim_hal_store_list(const char *dir, uint32_t index, char *name, uint32_t name_max, uint32_t *bytes, int *is_dir)
{
    (void)dir, (void)index, (void)name, (void)name_max, (void)bytes, (void)is_dir;
    return -1;
}

int jim_hal_store_protected(const char *path)
{
    (void)path;
    return 0;
}

int32_t jim_hal_store_read(const char *path, uint32_t offset, void *buf, uint32_t max)
{
    (void)path, (void)offset, (void)buf, (void)max;
    return -1;
}

int jim_hal_store_write(const char *path, const void *head, uint32_t head_bytes, const void *body, uint32_t body_bytes)
{
    (void)path, (void)head, (void)head_bytes, (void)body, (void)body_bytes;
    return -1;
}

int jim_hal_store_write_begin(const char *path, uint32_t bytes)
{
    (void)path, (void)bytes;
    return -1;
}

int32_t jim_hal_store_write_part(const void *data, uint32_t bytes)
{
    (void)data, (void)bytes;
    return -1;
}

void jim_hal_store_write_abort(void)
{
}

int jim_hal_store_remove(const char *path)
{
    (void)path;
    return -1;
}

void jim_hal_log(jim_log_level level, const char *module, const char *text)
{
    (void)level;
    (void)module;
    (void)text;
}

/* ---- helpers ---- */

static jim_sound a, b;
static uint8_t file[JIM_SOUND_MAX], copy[JIM_SOUND_MAX];

static int same_module(const jim_sound_module *p, const jim_sound_module *q);

static int same_sound(const jim_sound *x, const jim_sound *y)
{
    if (x->channel != y->channel || x->count != y->count || x->mod_count != y->mod_count) {
        return 0;
    }
    for (unsigned m = 0; m < x->mod_count; m++) {
        if (!same_module(&x->mods[m], &y->mods[m]) || x->mods[m].target_place != y->mods[m].target_place ||
            x->mods[m].target_param != y->mods[m].target_param || x->mods[m].target_unit != y->mods[m].target_unit) {
            return 0;
        }
    }
    for (unsigned i = 0; i <= JIM_NAME_MAX; i++) {
        if (x->name[i] != y->name[i]) {
            return 0;
        }
        if (!x->name[i]) {
            break;
        }
    }
    for (unsigned m = 0; m < x->count; m++) {
        if (!same_module(&x->modules[m], &y->modules[m])) {
            return 0;
        }
    }
    return 1;
}

static int same_module(const jim_sound_module *p, const jim_sound_module *q)
{
    {
        if (p->place != q->place || p->state_version != q->state_version || p->state_bytes != q->state_bytes ||
            p->off != q->off) {
            return 0;
        }
        for (unsigned i = 0; i < JIM_SOUND_ID_MAX && (p->id[i] || q->id[i]); i++) {
            if (p->id[i] != q->id[i]) {
                return 0;
            }
        }
        for (unsigned i = 0; i < JIM_SAMPLE_NAME_MAX && (p->sample[i] || q->sample[i]); i++) {
            if (p->sample[i] != q->sample[i]) {
                return 0;
            }
        }
        for (unsigned v = 0; v < JIM_PARAM_COUNT; v++) {
            if (p->values[v] != q->values[v]) {
                return 0;
            }
        }
        for (uint32_t i = 0; i < p->state_bytes; i++) {
            if (p->state[i] != q->state[i]) {
                return 0;
            }
        }
    }
    return 1;
}

static void put_id(char *out, const char *s)
{
    jim_str_copy(out, (int)JIM_SOUND_ID_MAX, s);
}

/* A sound with a source and an effect, a state blob and a sample's path: every field used. */
static void example(jim_sound *s)
{
    jim_str_copy(s->name, (int)sizeof s->name, "bass 2");
    s->channel = JIM_SOUND_SYNTH;
    s->count = 2;
    jim_sound_module *m = &s->modules[0];
    m->place = 0;
    put_id(m->id, "org.jimos.sub"); /* an example id: the format's bytes are frozen (the engine it named is gone, E154) */
    m->state_version = 3;
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        m->values[p] = p < 4 ? (int16_t)(1000 * (p + 1)) : (int16_t)JIM_SOUND_NO_VALUE;
    }
    jim_str_copy(m->sample, (int)JIM_SAMPLE_NAME_MAX, "content/audio/drum/kick.raw"); /* E139: where it is */
    m->state_bytes = 5;
    for (unsigned i = 0; i < 5; i++) {
        m->state[i] = (uint8_t)(0xA0 + i);
    }
    m = &s->modules[1];
    m->place = 1;
    put_id(m->id, "org.jimos.drive");
    m->state_version = 0;
    for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
        m->values[p] = (int16_t)(p == 0 ? Q15_MAX : 0);
    }
    m->sample[0] = 0;
    m->state_bytes = 0;
    s->mod_count = 0;
}

static int32_t encoded(void)
{
    example(&a);
    return jim_sound_encode(&a, file, sizeof file);
}

/* ---- tests ---- */

static void test_crc32(void)
{
    const uint8_t check[9] = { '1', '2', '3', '4', '5', '6', '7', '8', '9' };
    CHECK_EQ_I(jim_sound_crc32(check, 9), 0xCBF43926u); /* CRC-32's standard check value */
    CHECK_EQ_I(jim_sound_crc32(check, 0), 0);
}

/* The format is frozen: these bytes are what JimOS writes, and must always read. */
static void test_exact_bytes(void)
{
    const int32_t n = encoded();
    /* header 16; NAME 8 + 8; CHAN 8 + 4; MODL 8 + 72 (1+1+13+2+1+16+1+27+4+5+1 = 72); MODL 8 + 44
     * (1+1+15+2+1+16+1+4+1 = 42); the last byte of each: off */
    CHECK_EQ_I(n, 16 + 16 + 12 + 80 + 52);
    CHECK(file[0] == 'J' && file[1] == 'S' && file[2] == 'N' && file[3] == 'D');
    CHECK_EQ_I(file[4] | file[5] << 8, JIM_SOUND_FORMAT);
    CHECK_EQ_I(file[8] | file[9] << 8 | file[10] << 16 | (uint32_t)file[11] << 24, n - 16);
    CHECK(file[16] == 'N' && file[17] == 'A' && file[18] == 'M' && file[19] == 'E');
    CHECK_EQ_I(file[20], 6);
    CHECK(file[24] == 'b' && file[29] == '2' && file[30] == 0 && file[31] == 0); /* padded with zeros */
    CHECK(file[32] == 'C' && file[40] == JIM_SOUND_SYNTH);
    CHECK(file[44] == 'M' && file[45] == 'O' && file[46] == 'D' && file[47] == 'L');
    CHECK_EQ_I(file[48], 72);
    CHECK_EQ_I(file[52], 0);  /* place */
    CHECK_EQ_I(file[53], 13); /* id length */
    CHECK_EQ_I(file[67] | file[68] << 8, 3); /* state version */
    CHECK_EQ_I(file[69], 8);                 /* values */
    CHECK_EQ_I(file[70] | file[71] << 8, 1000);
    CHECK_EQ_I(file[78] | file[79] << 8, 0xFFFF); /* no value */
    CHECK_EQ_I(file[86], 27);                /* the sample's path: its length, then it */
    CHECK(file[87] == 'c' && file[113] == 'w');
    CHECK_EQ_I(file[52 + 71], 0);            /* on */
    CHECK_EQ_I(jim_sound_crc32(file, (uint32_t)n), 0xF1145581u); /* the whole file: changes only with the format */
}

/* Modulators (2026-12-04): MODU chunks in the list's order, each with its off and its target in the sound; an effect
 * turned off keeps its off. Read back as written. */
static void test_modulators(void)
{
    example(&a);
    a.modules[1].off = 1;
    a.mod_count = 2;
    for (unsigned i = 0; i < 2; i++) {
        jim_sound_module *m = &a.mods[i];
        m->place = (uint8_t)i;
        put_id(m->id, i ? "org.jimos.env" : "org.jimos.lfo");
        m->state_version = (uint16_t)(i + 1);
        for (unsigned p = 0; p < JIM_PARAM_COUNT; p++) {
            m->values[p] = (int16_t)(100 * p + i);
        }
        m->sample[0] = 0;
        m->state_bytes = 2;
        m->state[0] = 0x55, m->state[1] = (uint8_t)i;
        m->off = (uint8_t)i;
        m->target_place = (int8_t)(i ? -1 : 1);
        m->target_param = (int8_t)(i ? -1 : 3);
        m->target_unit = (int8_t)(i ? 4 : -1); /* the second: another unit's place (as the master's may) */
        m->target_place = (int8_t)(i ? 2 : 1);
        m->target_param = (int8_t)(i ? 5 : 3);
    }
    const int32_t n = jim_sound_encode(&a, file, sizeof file);
    CHECK(n > 0);
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)n), JIM_SOUND_OK);
    CHECK_EQ_I(b.mod_count, 2);
    CHECK_EQ_I(b.modules[1].off, 1);
    CHECK_EQ_I(b.mods[0].target_place, 1);
    CHECK_EQ_I(b.mods[0].target_param, 3);
    CHECK_EQ_I(b.mods[1].off, 1);
    CHECK_EQ_I(b.mods[1].target_unit, 4);
    CHECK_EQ_I(b.mods[1].target_place, 2);
    CHECK_EQ_I(b.mods[0].target_unit, -1);
    CHECK(same_sound(&a, &b));
    a.mods[0].place = JIM_MODS_MAX; /* out of range: refused */
    CHECK_EQ_I(jim_sound_encode(&a, file, sizeof file), -1);
    a.mod_count = 0;
}

/* E139: a sample's path up to 96 characters (jim/module.h's JIM_SAMPLE_PATH_MAX) round-trips; a longer one can't be
 * written. */
static void test_long_path(void)
{
    example(&a);
    char *path = a.modules[0].sample;
    jim_str_copy(path, (int)JIM_SAMPLE_NAME_MAX, "user/audio/synth/");
    for (unsigned i = 17; i < JIM_SAMPLE_PATH_MAX - 4u; i++) {
        path[i] = 'x';
    }
    path[JIM_SAMPLE_PATH_MAX - 4u] = 0;
    jim_str_append(path, (int)JIM_SAMPLE_NAME_MAX, ".raw");
    int len = 0;
    while (path[len]) {
        len++;
    }
    CHECK_EQ_I(len, (int)JIM_SAMPLE_PATH_MAX);
    const int32_t n = jim_sound_encode(&a, file, sizeof file);
    CHECK(n > 0);
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)n), JIM_SOUND_OK);
    CHECK(same_sound(&a, &b));
    path[JIM_SAMPLE_PATH_MAX] = 'x'; /* no terminator in the field: too long */
    CHECK_EQ_I(jim_sound_encode(&a, file, sizeof file), -1);
}

static void test_round_trip(void)
{
    const int32_t n = encoded();
    CHECK(n > 0);
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)n), JIM_SOUND_OK);
    CHECK(same_sound(&a, &b));
    CHECK_EQ_I(b.modules[0].values[5], JIM_SOUND_NO_VALUE);
    /* a file read and written again is the same bytes */
    CHECK_EQ_I(jim_sound_encode(&b, copy, sizeof copy), n);
    int same = 1;
    for (int32_t i = 0; i < n; i++) {
        same &= file[i] == copy[i];
    }
    CHECK(same);
}

/* ADR 0009: the voice bank (T2) kept with a sound: the VOIC chunk, read back as written; a file without one has none. */
static void test_voice_bank(void)
{
    const int32_t plain = encoded();
    CHECK(plain > 0);
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)plain), JIM_SOUND_OK);
    CHECK_EQ_I(b.has_voice, 0);
    a.has_voice = 1;
    for (int p = 0; p < 8; p++) {
        a.voice[p] = (int16_t)(1000 * p + 7);
    }
    const int32_t n = encoded();
    CHECK_EQ_I(n, plain + 8 + 1 + 16 + 3); /* the chunk: tag and length, count, eight values, padding */
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)n), JIM_SOUND_OK);
    CHECK_EQ_I(b.has_voice, 1);
    CHECK_EQ_I(b.voice[0], 7);
    CHECK_EQ_I(b.voice[7], 7007);
    CHECK_EQ_I(b.voice_count, 8); /* E293: a sound from before the settings since: they start as a channel does */
    /* with them: VOI2 after it, read back as written; VOIC is what it was, so an older JimOS reads its eight */
    a.voice_count = 16;
    for (int p = 8; p < 16; p++) {
        a.voice[p] = (int16_t)(2000 * p + 3);
    }
    const int32_t more = encoded();
    CHECK_EQ_I(more, n + 8 + 1 + 16 + 3);
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)more), JIM_SOUND_OK);
    CHECK_EQ_I(b.voice_count, 16);
    CHECK_EQ_I(b.voice[7], 7007);
    CHECK_EQ_I(b.voice[8], 16003);
    CHECK_EQ_I(b.voice[15], 30003);
    a.voice_count = 11; /* fewer (a file from a version between): those, and the count */
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)encoded()), JIM_SOUND_OK);
    CHECK_EQ_I(b.voice_count, 11);
    CHECK_EQ_I(b.voice[10], 20003);
    a.voice_count = 18; /* E314: the settings from the seventeenth on: VOI3, and VOI2 what it was */
    a.voice[16] = 1234;
    a.voice[17] = 32767;
    const int32_t third = encoded();
    CHECK_EQ_I(third, more + 8 + 1 + 4 + 3);
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)third), JIM_SOUND_OK);
    CHECK_EQ_I(b.voice_count, 18);
    CHECK_EQ_I(b.voice[15], 30003);
    CHECK_EQ_I(b.voice[16], 1234);
    CHECK_EQ_I(b.voice[17], 32767);
    a.voice_count = 19; /* E352: the bend glide, synced to 1/4: VOI3 of three */
    a.voice[18] = 26213;
    const int32_t fourth = encoded();
    CHECK_EQ_I(fourth, third); /* two bytes more in the chunk, inside its padding */
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)fourth), JIM_SOUND_OK);
    CHECK_EQ_I(b.voice_count, 19);
    CHECK_EQ_I(b.voice[17], 32767);
    CHECK_EQ_I(b.voice[18], 26213);
    a.voice_count = JIM_EXPRESSION_MAX + 1; /* more than an expression can have: not written */
    CHECK(encoded() < 0);
    a.voice_count = 0;
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)encoded()), JIM_SOUND_OK);
    CHECK_EQ_I(b.has_curve, 0); /* a sound saved before E292: no curve in it (it plays the classic one of its four) */
    CHECK_EQ_I(b.has_tuning, 0);
    a.has_voice = 0;
}

/* E292: the envelope's curve and the tuning kept with a sound's voice bank: CURV and TUNE, read back as written; one
 * the core wouldn't play isn't written, and one in a file is refused. */
static void test_shapes(void)
{
    a.has_voice = 1;
    const int32_t plain = encoded();
    a.has_curve = 1;
    a.curve = (jim_curve){ .held = 3, .released = 2, .loop = 2 };
    a.curve.segment[0] = (jim_curve_segment){ .kind = JIM_CURVE_HOLD, .rate = 40 };
    a.curve.segment[1] = (jim_curve_segment){ .kind = JIM_CURVE_LINE, .target = Q31_MAX, .rate = 1 << 24 };
    a.curve.segment[2] = (jim_curve_segment){ .kind = JIM_CURVE_EASE, .target = Q31_MAX / 3, .rate = 2000000000 };
    a.curve.segment[3] = (jim_curve_segment){ .kind = JIM_CURVE_LINE, .target = Q31_MAX / 2, .rate = 1 << 26 };
    a.curve.segment[4] = (jim_curve_segment){ .kind = JIM_CURVE_FALL, .target = 0, .rate = 2100000000 };
    CHECK(jim_curve_ok(&a.curve));
    int32_t n = encoded();
    CHECK_EQ_I(n, plain + 8 + 3 + 5 * 9); /* tag and length; held, released, loop; a kind, a target and a rate each */
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)n), JIM_SOUND_OK);
    CHECK_EQ_I(b.has_curve, 1);
    CHECK(jim_curve_same(&a.curve, &b.curve));
    CHECK_EQ_I(b.has_tuning, 0);
    /* the file's curve changed to one the core wouldn't play (no released part): the sound is refused */
    {
        uint32_t at = 0;
        for (uint32_t i = 0; i + 4 <= (uint32_t)n; i++) {
            if (file[i] == 'C' && file[i + 1] == 'U' && file[i + 2] == 'R' && file[i + 3] == 'V') {
                at = i;
            }
        }
        CHECK(at != 0);
        file[at + 8 + 1] = 0;
        CHECK(jim_sound_decode(&b, file, (uint32_t)n) != JIM_SOUND_OK);
    }
    a.curve.segment[1].rate = 0; /* a line that never arrives: not written */
    CHECK(encoded() < 0);
    a.has_curve = 0;
    a.has_tuning = 1;
    a.tuning = (jim_tuning){ .offset = { 0, -100, 39, 156, -137, -20, -117, 20, -78, -156, 176, -117 },
                             .reference = -318 };
    n = encoded();
    CHECK_EQ_I(n, plain + 8 + 26 + 2); /* twelve offsets and the reference, padded */
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)n), JIM_SOUND_OK);
    CHECK_EQ_I(b.has_curve, 0);
    CHECK_EQ_I(b.has_tuning, 1);
    for (int i = 0; i < 12; i++) {
        CHECK_EQ_I(b.tuning.offset[i], a.tuning.offset[i]);
    }
    CHECK_EQ_I(b.tuning.reference, -318);
    a.tuning.offset[3] = 12001; /* past an octave: not written */
    CHECK(encoded() < 0);
    a.has_tuning = 0;
    a.has_voice = 0;
}

/* E163: drum mode's dynamic envelope kept with a sound: the DENV chunk, read back as written; a file without one has
 * none; a wrong count is refused. */
static void test_drum_env(void)
{
    const int32_t plain = encoded();
    CHECK(plain > 0);
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)plain), JIM_SOUND_OK);
    CHECK_EQ_I(b.has_drum_env, 0);
    a.has_drum_env = 1;
    for (int p = 0; p < 4; p++) {
        a.drum_env[p] = (int16_t)(8000 * p + 11);
    }
    const int32_t n = encoded();
    CHECK_EQ_I(n, plain + 8 + 1 + 8 + 3); /* the chunk: tag and length, count, four values, padding */
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)n), JIM_SOUND_OK);
    CHECK_EQ_I(b.has_drum_env, 1);
    CHECK_EQ_I(b.has_voice, 0);
    CHECK_EQ_I(b.drum_env[0], 11);
    CHECK_EQ_I(b.drum_env[3], 24011);
    for (int32_t i = 8; i + 4 < n; i++) { /* the count byte made wrong: refused (the CRC fixed up to reach it) */
        if (file[i] == 'D' && file[i + 1] == 'E' && file[i + 2] == 'N' && file[i + 3] == 'V') {
            file[i + 8] = 5;
            const uint32_t crc = jim_sound_crc32(file + 16, (uint32_t)n - 16u);
            file[12] = (uint8_t)crc, file[13] = (uint8_t)(crc >> 8), file[14] = (uint8_t)(crc >> 16);
            file[15] = (uint8_t)(crc >> 24);
            CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)n), JIM_SOUND_MALFORMED);
            break;
        }
    }
    a.has_drum_env = 0;
}

static void test_factory_presets(void)
{
    const jim_module *const modules[] = { &jim_engine_gears, &jim_engine_bricks, &jim_engine_drumsynth };
    for (unsigned i = 0; i < 3; i++) {
        const jim_module *m = modules[i];
        for (int p = -1; p < (int)m->preset_count; p++) { /* -1: init */
            jim_sound_from_preset(&a, i == 2 ? JIM_SOUND_DRUM : JIM_SOUND_SYNTH, m, p < 0 ? 0 : &m->presets[p]);
            const int32_t n = jim_sound_encode(&a, file, sizeof file);
            CHECK(n > 0);
            CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)n), JIM_SOUND_OK);
            CHECK(same_sound(&a, &b));
        }
    }
}

/* E335: the expression module kept with a sound, by id (EXPR), read back as written; a file without it names none, so
 * the channel keeps its own; an empty or overlong id in a file is refused. A factory preset of an instrument playing
 * by the expression holds its settings at their start and names no module. */
static void test_expression_module(void)
{
    const int32_t plain = encoded();
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)plain), JIM_SOUND_OK);
    CHECK_EQ_I(b.expression[0], 0);
    jim_str_copy(a.expression, (int)sizeof a.expression, "org.jimos.swell");
    const int32_t n = encoded();
    CHECK_EQ_I(n, plain + 8 + 1 + 15); /* tag and length, the id's length, the id (16 bytes: no padding) */
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)n), JIM_SOUND_OK);
    CHECK(jim_str_equal(b.expression, "org.jimos.swell"));
    CHECK(same_sound(&a, &b));
    for (int32_t i = 0; i + 4 <= n; i++) { /* the id's length byte, after the tag and the chunk's length */
        if (file[i] == 'E' && file[i + 1] == 'X' && file[i + 2] == 'P' && file[i + 3] == 'R') {
            for (int32_t k = 0; k < n; k++) {
                copy[k] = file[k];
            }
            copy[i + 8] = 0; /* no id */
            const uint32_t body = (uint32_t)n - 16u;
            const uint32_t crc = jim_sound_crc32(copy + 16, body);
            for (int k = 0; k < 4; k++) {
                copy[12 + k] = (uint8_t)(crc >> (8 * k));
            }
            CHECK_EQ_I(jim_sound_decode(&b, copy, (uint32_t)n), JIM_SOUND_MALFORMED);
            copy[i + 8] = 16; /* longer than its chunk */
            const uint32_t crc2 = jim_sound_crc32(copy + 16, body);
            for (int k = 0; k < 4; k++) {
                copy[12 + k] = (uint8_t)(crc2 >> (8 * k));
            }
            CHECK_EQ_I(jim_sound_decode(&b, copy, (uint32_t)n), JIM_SOUND_MALFORMED);
        }
    }
    a.expression[0] = 0;
    jim_sound_from_preset(&b, JIM_SOUND_SYNTH, &jim_engine_bricks, 0);
    CHECK_EQ_I(b.has_voice, 1);
    CHECK_EQ_I(b.voice_count, JIM_EXPRESSION_SYNTH_SETTINGS);
    CHECK_EQ_I(b.voice[0], jim_state_style_initial(0, 0));
    CHECK_EQ_I(b.voice[JIM_EXPRESSION_SYNTH_SETTINGS - 1], jim_state_style_initial(0, JIM_EXPRESSION_SYNTH_SETTINGS - 1));
    CHECK_EQ_I(b.has_curve, 0); /* the classic curve of its four, as a channel starts */
    CHECK_EQ_I(b.expression[0], 0);
    jim_sound_from_preset(&b, JIM_SOUND_DRUM, &jim_engine_drumsynth, 0);
    CHECK_EQ_I(b.has_voice, 0);
    CHECK_EQ_I(b.has_drum_env, 1);
    CHECK_EQ_I(b.drum_env[3], jim_state_style_initial(1, 3));
}

static void test_refusals(void)
{
    const int32_t n = encoded();
    CHECK_EQ_I(jim_sound_decode(&b, file, 3), JIM_SOUND_NOT_A_SOUND);
    CHECK_EQ_I(jim_sound_decode(&b, file, 10), JIM_SOUND_TRUNCATED);
    CHECK_EQ_I(jim_sound_decode(&b, file, (uint32_t)n - 1u), JIM_SOUND_TRUNCATED);
    for (int32_t i = 0; i < n; i++) {
        copy[i] = file[i];
    }
    copy[0] = 'X';
    CHECK_EQ_I(jim_sound_decode(&b, copy, (uint32_t)n), JIM_SOUND_NOT_A_SOUND);
    copy[0] = 'J';
    copy[30] ^= 1u; /* a byte of the body: the CRC catches it */
    CHECK_EQ_I(jim_sound_decode(&b, copy, (uint32_t)n), JIM_SOUND_CORRUPT);
    copy[30] ^= 1u;
    copy[4] = 2; /* a newer format */
    CHECK_EQ_I(jim_sound_decode(&b, copy, (uint32_t)n), JIM_SOUND_NEWER);
    copy[4] = 1;
    /* a chunk longer than the file, with a CRC that matches it */
    copy[20] = 200;
    const uint32_t crc = jim_sound_crc32(copy + 16, (uint32_t)n - 16u);
    copy[12] = (uint8_t)crc, copy[13] = (uint8_t)(crc >> 8), copy[14] = (uint8_t)(crc >> 16), copy[15] = (uint8_t)(crc >> 24);
    CHECK_EQ_I(jim_sound_decode(&b, copy, (uint32_t)n), JIM_SOUND_MALFORMED);
}

/* A file with a chunk this JimOS doesn't know (from a newer one) reads: the chunk is skipped. */
static void test_unknown_chunk(void)
{
    const int32_t n = encoded();
    for (int32_t i = 0; i < n; i++) {
        copy[i] = file[i];
    }
    const uint8_t extra[12] = { 'L', 'F', 'O', ' ', 3, 0, 0, 0, 1, 2, 3, 0 };
    for (unsigned i = 0; i < 12; i++) {
        copy[n + (int32_t)i] = extra[i];
    }
    const uint32_t total = (uint32_t)n + 12u, body = total - 16u, crc = jim_sound_crc32(copy + 16, body);
    copy[8] = (uint8_t)body, copy[9] = (uint8_t)(body >> 8), copy[10] = 0, copy[11] = 0;
    copy[12] = (uint8_t)crc, copy[13] = (uint8_t)(crc >> 8), copy[14] = (uint8_t)(crc >> 16), copy[15] = (uint8_t)(crc >> 24);
    CHECK_EQ_I(jim_sound_decode(&b, copy, total), JIM_SOUND_OK);
    CHECK(same_sound(&a, &b));
}

static void test_encode_limits(void)
{
    example(&a);
    CHECK_EQ_I(jim_sound_encode(&a, file, 100), -1); /* doesn't fit */
    jim_str_copy(a.name, (int)sizeof a.name, "twelve chars");
    CHECK(jim_sound_encode(&a, file, sizeof file) > 0);
    a.name[0] = 0;
    CHECK_EQ_I(jim_sound_encode(&a, file, sizeof file), -1); /* no name */
    example(&a);
    a.name[2] = '\n';
    CHECK_EQ_I(jim_sound_encode(&a, file, sizeof file), -1); /* not printable */
    example(&a);
    a.modules[0].state_bytes = JIM_STATE_MAX + 1u;
    CHECK_EQ_I(jim_sound_encode(&a, file, sizeof file), -1);
    example(&a);
    a.modules[1].place = 0; /* only the first module is the source */
    CHECK_EQ_I(jim_sound_encode(&a, file, sizeof file), -1);
    example(&a);
    a.modules[0].state_bytes = JIM_STATE_MAX; /* the biggest state, with the effect, fits a file */
    CHECK(jim_sound_encode(&a, file, sizeof file) > 0);
}

int main(void)
{
    RUN(test_crc32);
    RUN(test_exact_bytes);
    RUN(test_modulators);
    RUN(test_round_trip);
    RUN(test_long_path);
    RUN(test_voice_bank);
    RUN(test_shapes);
    RUN(test_drum_env);
    RUN(test_factory_presets);
    RUN(test_expression_module);
    RUN(test_refusals);
    RUN(test_unknown_chunk);
    RUN(test_encode_limits);
    return test_summary();
}

/* M7: no streaming here: files are written whole */
int jim_hal_store_stream_begin(const char *path, uint32_t head_bytes)
{
    (void)path, (void)head_bytes;
    return -1;
}

int32_t jim_hal_store_stream(int handle, const void *data, uint32_t bytes)
{
    (void)handle, (void)data, (void)bytes;
    return -1;
}

int jim_hal_store_stream_end(int handle, const void *head)
{
    (void)handle, (void)head;
    return -1;
}

void jim_hal_store_stream_abort(int handle)
{
    (void)handle;
}

/* no storage figures here (the settings' storage page) */
int jim_hal_storage_info(jim_storage_info *out)
{
    (void)out;
    return -1;
}

/* no disk mode here */
int jim_hal_disk_mode(int on)
{
    (void)on;
    return -1;
}

void jim_hal_disk_info(jim_disk_info *out)
{
    jim_disk_info none = { 0 };
    *out = none;
}

/* M7: no input gain here */
int jim_hal_input_gain(int32_t half_db)
{
    return half_db;
}
