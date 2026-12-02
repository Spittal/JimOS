/*
 * The core's sound (jim/os.h, E48; M4 slots, tape.md T1): a module in each slot, synth and tape, chained: the synth
 * renders, the tape takes that as its input (what is heard) and adds its own playback. Events go from the main loop
 * (jim_os_input) to the audio path (jim_os_audio) through a lock-free single-producer, single-consumer queue, each
 * addressed to a slot.
 */
#include "audio.h"

#include "jim/hal.h"

#define DRUM_CHUNK 64u /* E98: the drum slot's mixing buffer, frames */

#define QUEUE 64u /* a power of two */

static struct {
    const jim_module *module;
    void *state;
    int ready;
} slots[JIM_SLOTS];
static struct {
    uint8_t slot;
    jim_event event;
} queue[QUEUE];
static volatile uint32_t head, tail; /* head: written by the producer only; tail: by the consumer only */
static const q31 *in_left, *in_right; /* E80: this block's input, if the platform has one */
static uint32_t in_frames;
static volatile int monitor; /* the mic key: the input is heard (and so recorded) */

uint32_t jim_audio_mark(void)
{
    return head;
}

int jim_audio_reached(uint32_t mark)
{
    return (int32_t)(tail - mark) >= 0;
}

static q31 add_sat(q31 a, q31 b)
{
    const uint32_t s = (uint32_t)a + (uint32_t)b;
    if ((int32_t)(((uint32_t)a ^ s) & ((uint32_t)b ^ s)) < 0) {
        return a < 0 ? INT32_MIN : INT32_MAX;
    }
    return (q31)s;
}

void jim_audio_monitor(int on)
{
    monitor = on;
}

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

/* A name the screen can show: present, not empty, at most JIM_NAME_MAX characters. */
static int named(const char *name)
{
    if (!name || !name[0]) {
        return 0;
    }
    for (unsigned n = 0; name[n]; n++) {
        if (n >= JIM_NAME_MAX) {
            return 0;
        }
    }
    return 1;
}

/* Why the host refuses `e`, or null (ADR 0007: names are required, the owner, 2026-12-01). */
static const char *refusal(const jim_module *e, void *s, uint32_t size)
{
    if (!e || e->abi_version != JIM_MODULE_ABI_VERSION) {
        return "refused: not this module ABI version";
    }
    if (size < e->state_size || ((uintptr_t)s & (e->state_align - 1u)) != 0) {
        return "refused: state size or alignment";
    }
    if (!e->id || !e->id[0] || !named(e->name)) {
        return "refused: no id, or no name (12 characters at most)";
    }
    if (!e->process || !e->init || !e->handle_event) {
        return "refused: a callback missing";
    }
    for (unsigned p = 0; p < JIM_ENCODERS; p++) {
        if (!named(e->params[p].name)) {
            return "refused: each encoder's parameter needs a name (12 characters at most)";
        }
    }
    for (unsigned p = JIM_ENCODERS; p < JIM_PARAM_COUNT; p++) {
        if (e->params[p].name && !named(e->params[p].name)) {
            return "refused: a shift parameter's name is empty or over 12 characters";
        }
    }
    for (unsigned t = 0; t < JIM_TAP_COUNT; t++) {
        if (e->taps[t] && !named(e->taps[t])) {
            return "refused: a tap's name is empty or over 12 characters";
        }
    }
    return 0;
}

void jim_os_set_module(jim_slot slot, const jim_module *e, void *s, uint32_t size, void *bulk, uint32_t bulk_bytes)
{
    if ((unsigned)slot >= JIM_SLOTS) {
        return;
    }
    slots[slot].ready = 0;
    const char *why = refusal(e, s, size);
    if (!why && e->kind != (slot == JIM_SLOT_TAPE ? JIM_MODULE_TAPE : JIM_MODULE_SYNTH)) { /* the drum slot: a synth */
        why = "refused: not a module of this slot's kind";
    }
    if (why) {
        jim_hal_log(JIM_LOG_ERROR, "module", why);
        return;
    }
    uint8_t *bytes = s;
    for (uint32_t i = 0; i < e->state_size; i++) {
        bytes[i] = 0;
    }
    if (!e->bulk_size) {
        bulk = 0;
        bulk_bytes = 0;
    }
    bulk_bytes = bulk && bulk_bytes > e->bulk_size ? e->bulk_size : bulk ? bulk_bytes : 0u;
    /* `bulk` comes zeroed from the platform: tens of MB, which on the unit only memory DMA may clear (the core's own
     * SDRAM traffic made the video underrun, E40, E63) */
    const jim_module_config config = { JIM_OS_AUDIO_MAX, bulk, bulk_bytes };
    e->init(s, &config);
    slots[slot].module = e;
    slots[slot].state = s;
    head = tail = 0;
    slots[slot].ready = 1;
}

void jim_os_set_engine(const jim_module *e, void *s, uint32_t size)
{
    jim_os_set_module(JIM_SLOT_SYNTH, e, s, size, 0, 0);
}

const jim_module *jim_audio_module(jim_slot slot)
{
    return (unsigned)slot < JIM_SLOTS && slots[slot].ready ? slots[slot].module : 0;
}

const void *jim_audio_state(jim_slot slot)
{
    return (unsigned)slot < JIM_SLOTS && slots[slot].ready ? slots[slot].state : 0;
}

void *jim_audio_state_idle(jim_slot slot)
{
    return (unsigned)slot < JIM_SLOTS && slots[slot].ready ? slots[slot].state : 0;
}

int jim_audio_send(jim_slot slot, const jim_event *event)
{
    const uint32_t h = head;
    if (h - tail >= QUEUE) {
        return -1; /* full: dropped */
    }
    queue[h & (QUEUE - 1u)].slot = (uint8_t)slot;
    queue[h & (QUEUE - 1u)].event = *event;
    __asm__ volatile("" ::: "memory");
    head = h + 1u;
    return 0;
}

void jim_os_audio(q31 *left, q31 *right, uint32_t frames)
{
    for (uint32_t t = tail; t != head; t++) {
        const unsigned slot = queue[t & (QUEUE - 1u)].slot;
        if (slot < JIM_SLOTS && slots[slot].ready) {
            slots[slot].module->handle_event(slots[slot].state, &queue[t & (QUEUE - 1u)].event);
        }
        __asm__ volatile("" ::: "memory");
        tail = t + 1u;
    }
    const uint32_t total = frames;
    while (frames) {
        const uint32_t n = frames < JIM_OS_AUDIO_MAX ? frames : JIM_OS_AUDIO_MAX;
        if (slots[JIM_SLOT_SYNTH].ready) {
            slots[JIM_SLOT_SYNTH].module->process(slots[JIM_SLOT_SYNTH].state, 0, 0, left, right, n);
        } else {
            for (uint32_t i = 0; i < n; i++) {
                left[i] = right[i] = 0;
            }
        }
        if (slots[JIM_SLOT_DRUM].ready) { /* E98: the drum, added to the synth, through a short buffer (L1 is tight) */
            static q31 drum_left[DRUM_CHUNK], drum_right[DRUM_CHUNK];
            for (uint32_t at = 0; at < n; at += DRUM_CHUNK) {
                const uint32_t m = n - at < DRUM_CHUNK ? n - at : DRUM_CHUNK;
                slots[JIM_SLOT_DRUM].module->process(slots[JIM_SLOT_DRUM].state, 0, 0, drum_left, drum_right, m);
                for (uint32_t i = 0; i < m; i++) {
                    left[at + i] = add_sat(left[at + i], drum_left[i]);
                    right[at + i] = add_sat(right[at + i], drum_right[i]);
                }
            }
        }
        const uint32_t done = total - frames;
        if (monitor && in_frames >= done + n) { /* the input, heard, added with saturation */
            for (uint32_t i = 0; i < n; i++) {
                left[i] = add_sat(left[i], in_left[done + i]);
                right[i] = add_sat(right[i], in_right[done + i]);
            }
        }
        if (slots[JIM_SLOT_TAPE].ready) { /* the chain: the tape hears the synth, in place (ADR 0007) */
            slots[JIM_SLOT_TAPE].module->process(slots[JIM_SLOT_TAPE].state, left, right, left, right, n);
        }
        left += n;
        right += n;
        frames -= n;
    }
}
