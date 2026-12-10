#include "jim/dsp/curve.h"

#include "tables.h"

/* All of this but jim_curve_tick_paced runs when a curve is made or changed, never a tick: cold (SDRAM on the unit). */
#if defined(__GNUC__)
#define CURVE_COLD __attribute__((cold))
#else
#define CURVE_COLD
#endif

CURVE_COLD int jim_curve_ok(const jim_curve *c)
{
    const unsigned held = c->held, released = c->released, used = held + released;
    if (held < 1u || released < 1u || used > JIM_CURVE_SEGMENTS || c->loop > held || c->zero) {
        return 0;
    }
    for (unsigned i = 0; i < JIM_CURVE_SEGMENTS; i++) {
        const jim_curve_segment *s = &c->segment[i];
        if (s->zero[0] | s->zero[1] | s->zero[2]) {
            return 0;
        }
        if (i >= used) {
            if (s->target | s->rate | s->kind) {
                return 0;
            }
            continue;
        }
        switch (s->kind) {
        case JIM_CURVE_LINE:
            if (s->target < 0 || s->rate < JIM_CURVE_STEP_MIN) {
                return 0;
            }
            break;
        case JIM_CURVE_FALL:
        case JIM_CURVE_EASE:
            if (s->target < 0 || s->rate < 0 || s->rate > JIM_CURVE_FACTOR_MAX) {
                return 0;
            }
            break;
        case JIM_CURVE_HOLD:
            if (s->target != 0 || s->rate < 1 || s->rate > JIM_CURVE_HOLD_MAX) {
                return 0;
            }
            break;
        default: return 0;
        }
    }
    if (!c->loop && c->segment[held - 1u].kind == JIM_CURVE_HOLD) {
        return 0; /* nothing to wait at */
    }
    return c->segment[used - 1u].kind != JIM_CURVE_HOLD && c->segment[used - 1u].target == 0;
}

CURVE_COLD int jim_curve_same(const jim_curve *a, const jim_curve *b)
{
    if (a->held != b->held || a->released != b->released || a->loop != b->loop) {
        return 0;
    }
    for (unsigned i = 0; i < JIM_CURVE_SEGMENTS; i++) {
        if (a->segment[i].target != b->segment[i].target || a->segment[i].rate != b->segment[i].rate ||
            a->segment[i].kind != b->segment[i].kind) {
            return 0;
        }
    }
    return 1;
}

/* Control ticks in `us` microseconds, rounded down: us * 44100 / (32 * 10^6), in 32 bits (us / 64 * 441 / 5000). */
static CURVE_COLD uint32_t ticks_in(uint32_t us)
{
    return (us > 60000000u ? 60000000u : us) / 64u * 441u / 5000u;
}

CURVE_COLD q31 jim_curve_line_step(uint32_t us)
{
    const uint32_t ticks = ticks_in(us);
    const q31 step = ticks > 1u ? (q31)((uint32_t)Q31_MAX / ticks + 1u) : Q31_MAX;
    return step < JIM_CURVE_STEP_MIN ? JIM_CURVE_STEP_MIN : step;
}

/* exp(-x) for x = ln(1000) / ticks, six terms of its series by Horner's rule in Q31 (x < 1 from 7 ticks on, where
 * the terms left out are under 0.02 % of the result). */
CURVE_COLD q31 jim_curve_fall_factor(uint32_t us)
{
    uint32_t ticks = ticks_in(us);
    ticks = ticks < 7u ? 7u : ticks;
    const q31 x = (q31)((1854286438u / ticks) << 3); /* ln(1000) * 2^28 / ticks, then Q31 */
    q31 t = Q31_MAX;
    for (int32_t k = 6; k >= 2; k--) {
        t = Q31_MAX - q31_mul_q31(x / k, t);
    }
    t = Q31_MAX - q31_mul_q31(x, t);
    return t < 0 ? 0 : t > JIM_CURVE_FACTOR_MAX ? JIM_CURVE_FACTOR_MAX : t;
}

CURVE_COLD q31 jim_curve_hold_ticks(uint32_t us)
{
    const uint32_t ticks = ticks_in(us);
    return (q31)(ticks < 1u ? 1u : ticks > (uint32_t)JIM_CURVE_HOLD_MAX ? (uint32_t)JIM_CURVE_HOLD_MAX : ticks);
}

CURVE_COLD int32_t jim_curve_knob_interp(const int32_t *table, q15 v)
{
    const uint32_t u = v < 0 ? 0u : (uint32_t)v;
    const uint32_t i = u >> 8, f = u & 255u;
    const int32_t d = table[i + 1] - table[i];
    /* floor(d * f / 256) exactly: d = 256 * (d >> 8) + (d & 255) */
    return table[i] + (d >> 8) * (int32_t)f + (int32_t)(((uint32_t)d & 255u) * f >> 8);
}

CURVE_COLD q31 jim_curve_line_step_knob(q15 knob)
{
    return jim_curve_knob_interp(jim_curve_line_table, knob);
}

CURVE_COLD q31 jim_curve_fall_factor_knob(q15 knob)
{
    return jim_curve_knob_interp(jim_curve_fall_table, knob);
}

CURVE_COLD uint32_t jim_curve_exp2_q16(uint32_t x)
{
    const uint32_t f = x & 0xFFFFu;
    uint32_t p = 5157u;
    p = 14820u + (p * f >> 16);
    p = 45559u + (p * f >> 16);
    p = 65536u + (p * f >> 16);
    return p << (x >> 16);
}

CURVE_COLD uint32_t jim_curve_knob_us(uint32_t base_us, uint32_t log2_ratio_q16, q15 knob)
{
    const uint32_t v = knob < 0 ? 0u : (uint32_t)knob;
    const uint32_t x = (v * (log2_ratio_q16 >> 8) / Q15_MAX) << 8;
    const uint32_t e = jim_curve_exp2_q16(x & 0xFFFFu);
    return (base_us * (e >> 4) >> 12) << (x >> 16);
}

CURVE_COLD uint32_t jim_curve_line_knob_us(q15 knob)
{
    return jim_curve_knob_us(1000u, 870824u, knob); /* 1 ms x 10^4 */
}

CURVE_COLD uint32_t jim_curve_fall_knob_us(q15 knob)
{
    return jim_curve_knob_us(5000u, 718654u, knob); /* 5 ms x 2000 */
}

CURVE_COLD void jim_curve_classic(jim_curve *out, q15 rise, q15 fall, q15 level, q15 end)
{
    *out = (jim_curve){ .held = 2, .released = 1 };
    out->segment[0] = (jim_curve_segment){ Q31_MAX, jim_curve_line_step_knob(rise), JIM_CURVE_LINE, { 0, 0, 0 } };
    out->segment[1] = (jim_curve_segment){ q15_to_q31(level < 0 ? 0 : level), jim_curve_fall_factor_knob(fall),
                                           JIM_CURVE_FALL, { 0, 0, 0 } };
    out->segment[2] = (jim_curve_segment){ 0, jim_curve_fall_factor_knob(end), JIM_CURVE_FALL, { 0, 0, 0 } };
}

CURVE_COLD void jim_curve_play_set(jim_curve_play *p, const jim_curve *c)
{
    const unsigned held = c->held, released = c->released, wait = held + 1u;
    for (unsigned s = 0; s < JIM_CURVE_STAGES; s++) {
        p->target[s] = 0;
        p->rate[s] = 0;
        p->kind[s] = JIM_CURVE_SILENT;
        p->kind[s + JIM_CURVE_STAGES] = JIM_CURVE_PACED;
        p->next[s] = 0;
    }
    for (unsigned i = 0; i < held + released; i++) {
        const unsigned s = i < held ? i + 1u : i + 2u;
        p->target[s] = c->segment[i].target;
        p->rate[s] = c->segment[i].rate;
        p->kind[s] = c->segment[i].kind;
        p->next[s] = (uint8_t)(i + 1u == held ? (c->loop ? c->loop : wait) : i + 1u == held + released ? 0u : s + 1u);
    }
    p->target[wait] = c->segment[held - 1u].target;
    p->kind[wait] = JIM_CURVE_WAIT;
    p->next[wait] = (uint8_t)wait;
    p->held = (uint8_t)held;
    p->released = (uint8_t)released;
}

CURVE_COLD void jim_curve_play_classic(jim_curve_play *p, q15 rise, q15 fall, q15 level, q15 end)
{
    for (unsigned s = 0; s < JIM_CURVE_STAGES; s++) {
        p->target[s] = 0;
        p->rate[s] = 0;
        p->kind[s] = JIM_CURVE_SILENT;
        p->kind[s + JIM_CURVE_STAGES] = JIM_CURVE_PACED;
        p->next[s] = 0;
    }
    p->target[1] = Q31_MAX;
    p->rate[1] = jim_curve_line_step_knob(rise);
    p->kind[1] = JIM_CURVE_LINE;
    p->next[1] = 2;
    p->target[2] = p->target[3] = q15_to_q31(level < 0 ? 0 : level);
    p->rate[2] = jim_curve_fall_factor_knob(fall);
    p->kind[2] = JIM_CURVE_FALL;
    p->next[2] = 3;
    p->kind[3] = JIM_CURVE_WAIT;
    p->next[3] = 3;
    p->rate[4] = jim_curve_fall_factor_knob(end);
    p->kind[4] = JIM_CURVE_FALL;
    p->held = 2;
    p->released = 1;
}

CURVE_COLD void jim_curve_play_moved(jim_curve_at *e, const jim_curve_play *p, unsigned was_held,
                                     unsigned was_released)
{
    const unsigned paced = e->stage >= JIM_CURVE_STAGES ? JIM_CURVE_STAGES : 0u;
    const unsigned s = e->stage - paced;
    unsigned to = s;
    (void)was_released;
    if (s == 0u) {
        return;
    }
    if (s <= was_held + 1u) { /* held, or waiting: the same segment, or where the held part ends now */
        if (s > p->held || s == was_held + 1u) {
            to = p->next[p->held];
        }
    } else { /* released */
        const unsigned r = s - (was_held + 2u);
        to = p->held + 2u + (r < p->released ? r : p->released - 1u);
    }
    if (to != s) {
        e->count = 0;
    }
    /* at another speed: paced on any stage but the wait */
    e->stage = (uint8_t)(to + (e->speed != JIM_CURVE_SPEED_ONE && p->kind[to] != JIM_CURVE_WAIT ? JIM_CURVE_STAGES : 0u));
}

/* round(256 * 2^((k - 33) / 8)), k = 1..49; [0] is never read (speed 0 is "as written": not paced). */
JIM_SLOW_RODATA const uint16_t jim_curve_speed_q8[JIM_CURVE_SPEEDS + 1u] = {
    256, 16,  17,  19,  21,  23,  25,  27,  29,  32,  35,  38,  41,  45,  49,  54,  59,
    64,  70,  76,  83,  91,  99,  108, 117, 128, 140, 152, 166, 181, 197, 215, 235, 256,
    279, 304, 332, 362, 395, 431, 470, 512, 558, 609, 664, 724, 790, 861, 939, 1024,
};

CURVE_COLD unsigned jim_curve_speed_for(int32_t octaves_q16)
{
    const int32_t e = octaves_q16 < -(4 << 16) ? -(4 << 16) : octaves_q16 > (2 << 16) ? (2 << 16) : octaves_q16;
    const int32_t k = (int32_t)JIM_CURVE_SPEED_UNITY + ((e * 8 + 32768) >> 16);
    return k == (int32_t)JIM_CURVE_SPEED_UNITY ? JIM_CURVE_SPEED_ONE : (unsigned)k;
}

/* Cold too: only a voice whose curve runs at another speed (velocity or key tracking on its times) comes here, and
 * L1 is kept for what every sound pays. */
CURVE_COLD q31 jim_curve_tick_paced(jim_curve_at *e, const jim_curve_play *p)
{
    /* the steps owed this tick: floor(n * s / 256) - floor((n - 1) * s / 256), n the clock (it wraps on a multiple
     * of 256, where both floors are whole) */
    const uint32_t s = jim_curve_speed_q8[e->speed], before = (uint32_t)(uint16_t)(p->clock - 1u);
    uint32_t steps = (((before + 1u) * s) >> 8) - ((before * s) >> 8);
    q31 level = e->level;
    e->stage = (uint8_t)(e->stage - JIM_CURVE_STAGES);
    while (steps-- && e->stage) {
        level = jim_curve_step(e, p, 0);
    }
    if (e->stage && p->kind[e->stage] != JIM_CURVE_WAIT) {
        e->stage = (uint8_t)(e->stage + JIM_CURVE_STAGES);
    }
    return level;
}
