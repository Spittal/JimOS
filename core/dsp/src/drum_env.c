#include "jim/dsp/drum_env.h"

/* The shape from its settings: once a setting changes (a turn), never per sample. */
static void shape_update(jim_drum_env_shape *s)
{
    const uint32_t region = (uint32_t)s->settings[JIM_DRUM_ENV_REGION];
    const uint32_t p0 = (region * JIM_DRUM_ENV_TRAVEL) >> 15, p1 = p0 + JIM_DRUM_ENV_PLATEAU;
    s->p0 = (uint16_t)p0;
    s->p1 = (uint16_t)p1;
    s->k_rise = p0 ? 0x80000000u / p0 : 0u;
    s->k_fall = 0x80000000u / (65536u - p1);
    s->flat = (uint8_t)(s->settings[JIM_DRUM_ENV_ATTACK] == Q15_MAX && s->settings[JIM_DRUM_ENV_MIDDLE] == Q15_MAX &&
                        s->settings[JIM_DRUM_ENV_RELEASE] == Q15_MAX);
}

void jim_drum_env_init(jim_drum_env_shape *shape)
{
    shape->settings[JIM_DRUM_ENV_ATTACK] = JIM_DRUM_ENV_INITIAL_LEVEL;
    shape->settings[JIM_DRUM_ENV_MIDDLE] = JIM_DRUM_ENV_INITIAL_LEVEL;
    shape->settings[JIM_DRUM_ENV_RELEASE] = JIM_DRUM_ENV_INITIAL_LEVEL;
    shape->settings[JIM_DRUM_ENV_REGION] = JIM_DRUM_ENV_INITIAL_REGION;
    shape_update(shape);
}

void jim_drum_env_set(jim_drum_env_shape *shape, unsigned index, q15 value)
{
    if (index >= JIM_DRUM_ENV_SETTINGS) {
        return;
    }
    shape->settings[index] = value < 0 ? 0 : value;
    shape_update(shape);
}

/* Off the audio path's steady state (as voice.c's VOICE_COLD: this layer can't include JIM_COLD): only after a
 * setting changed. On the unit it runs from SDRAM, keeping L1 for the per-hit code. */
#if defined(__GNUC__)
__attribute__((cold))
#endif
void jim_drum_env_follow(jim_drum_env_shape *shape, const q15 *settings)
{
    for (unsigned i = 0; i < JIM_DRUM_ENV_SETTINGS; i++) {
        if (settings[i] != shape->settings[i]) {
            jim_drum_env_set(shape, i, settings[i]);
        }
    }
}

void jim_drum_env_start(jim_drum_env *env, uint32_t length, uint32_t tick)
{
    env->phase = 0;
    length = length > JIM_DRUM_ENV_LENGTH_MAX ? JIM_DRUM_ENV_LENGTH_MAX : length;
    tick = tick > JIM_DRUM_ENV_TICK_MAX ? JIM_DRUM_ENV_TICK_MAX : tick;
    if (length <= tick) {
        env->step = JIM_DRUM_ENV_DONE;
        return;
    }
    /* floor((2^32 - 1) x tick / length) in two 32-bit divisions: q x tick + floor(r x tick / length), where
     * 2^32 - 1 = q x length + r; r x tick < length x tick < 2^32, and the sum is below 2^32 since length > tick */
    const uint32_t q = JIM_DRUM_ENV_DONE / length, r = JIM_DRUM_ENV_DONE - q * length;
    env->step = q * tick + (r * tick) / length;
}

uint32_t jim_drum_env_length(uint32_t frames, uint32_t speed_q16)
{
    const uint32_t f = frames > 0x3FFFFFu ? 0x3FFFFFu : frames;
    const uint32_t s = speed_q16 >> 6;
    return (f << 10) / (s ? s : 1u);
}
