/*
 * The core's sound (jim/os.h, E48): one instrument, played from the keyboard, its parameters on the encoders.
 * Events go from the main loop (jim_os_input) to the audio path (jim_os_audio) through a lock-free
 * single-producer, single-consumer queue.
 */
#include "audio.h"

#include "jim/hal.h"

#define QUEUE 64u /* a power of two */

static const jim_module *engine;
static void *state;
static jim_event queue[QUEUE];
static volatile uint32_t head, tail; /* head: written by the producer only; tail: by the consumer only */
static int ready;
static const q31 *in_left, *in_right; /* E80: this block's input, if the platform has one */
static uint32_t in_frames;

void jim_os_audio_in(const q31 *left, const q31 *right, uint32_t frames)
{
    in_left = left;
    in_right = right;
    in_frames = left && right ? frames : 0u;
}

uint32_t jim_os_audio_input(const q31 **left, const q31 **right)
{
    *left = in_left;
    *right = in_right;
    return in_frames;
}

void jim_os_set_engine(const jim_module *e, void *s, uint32_t size)
{
    ready = 0;
    if (!e || e->abi_version != JIM_MODULE_ABI_VERSION || size < e->state_size ||
        ((uintptr_t)s & (e->state_align - 1u)) != 0) {
        jim_hal_log(JIM_LOG_ERROR, "audio", "engine refused: ABI, state size or alignment");
        return;
    }
    uint8_t *bytes = s;
    for (uint32_t i = 0; i < e->state_size; i++) {
        bytes[i] = 0;
    }
    const jim_module_config config = { JIM_OS_AUDIO_MAX };
    e->init(s, &config);
    engine = e;
    state = s;
    head = tail = 0;
    ready = 1;
}

const jim_module *jim_audio_module(void)
{
    return ready ? engine : 0;
}

const void *jim_audio_state(void)
{
    return ready ? state : 0;
}

int jim_audio_send(const jim_event *event)
{
    const uint32_t h = head;
    if (h - tail >= QUEUE) {
        return -1; /* full: dropped */
    }
    queue[h & (QUEUE - 1u)] = *event;
    __asm__ volatile("" ::: "memory");
    head = h + 1u;
    return 0;
}

void jim_os_audio(q31 *left, q31 *right, uint32_t frames)
{
    if (!ready || frames == 0) {
        for (uint32_t i = 0; i < frames; i++) {
            left[i] = right[i] = 0;
        }
        return;
    }
    for (uint32_t t = tail; t != head; t++) {
        engine->handle_event(state, &queue[t & (QUEUE - 1u)]);
        __asm__ volatile("" ::: "memory");
        tail = t + 1u;
    }
    while (frames) {
        const uint32_t n = frames < JIM_OS_AUDIO_MAX ? frames : JIM_OS_AUDIO_MAX;
        engine->process(state, 0, 0, left, right, n);
        left += n;
        right += n;
        frames -= n;
    }
}
