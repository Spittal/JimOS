/* The sound from its source to the output, through one ring held at a fixed delay (sound.h).
 *
 * The source and the output run on two clocks (the unit's codec and this computer's sound device; or the simulator's
 * steps and the device), a few parts in 100,000 apart, and each hands over its sound in blocks. So some sound has to
 * wait in between: `target` frames, a fixed number, enough to cover the blocks. Nothing here finds the number or
 * changes it.
 *
 * Playing starts when the target is waiting. From then, each pull takes what the output asks for; when the smoothed
 * level is off the target by more than an eighth of it, the pull takes one frame more or one fewer and stretches it
 * over the block (linear interpolation: no step in the sound; under 1% in pitch, for as long as it takes). That is all
 * the drift needs. Running out is a gap: silence until the target is waiting again. More than twice the target
 * waiting (the output stood still) is a gap too: it jumps to the target. Gaps are counted; there should be none. */
#include "sound.h"

#include <stdatomic.h>
#include <string.h>

#define RING 16384u /* frames, a power of 2: 371 ms */
#define SMOOTH 64   /* the level follows the fill by 1/64 a pull */

static int16_t ring[RING * 2];
static _Atomic uint32_t in, out; /* frames pushed, pulled: free-running; `in` is the pusher's, `out` the puller's */
static uint32_t target;
static int playing;
static int32_t level; /* the fill at each pull, smoothed: frames x SMOOTH */
static _Atomic uint32_t gaps, level_frames;

void sound_start(uint32_t target_frames)
{
    target = target_frames < RING / 4u ? target_frames : RING / 4u;
}

void sound_push(const int16_t *pcm, uint32_t frames)
{
    uint32_t at = atomic_load(&in);
    const uint32_t room = RING - (at - atomic_load(&out));
    frames = frames < room ? frames : room;
    for (uint32_t i = 0; i < frames; i++, at++) {
        ring[(at % RING) * 2] = pcm[i * 2];
        ring[(at % RING) * 2 + 1] = pcm[i * 2 + 1];
    }
    atomic_store(&in, at);
}

void sound_pull(int16_t *pcm, uint32_t frames)
{
    uint32_t at = atomic_load(&out), fill = atomic_load(&in) - at;
    if (playing && fill > 2u * target) {
        playing = 0; /* far behind: start again at the target */
        atomic_fetch_add(&gaps, 1u);
    }
    if (!playing && fill >= target) {
        at += fill - target; /* at the target exactly, whatever had gathered */
        fill = target;
        playing = 1;
        level = (int32_t)(fill * SMOOTH);
    }
    level += (int32_t)fill - level / SMOOTH;
    atomic_store(&level_frames, (uint32_t)(level / SMOOTH));
    const int32_t off = level / SMOOTH - (int32_t)target, band = (int32_t)(target / 8u);
    const uint32_t take = frames + (off > band ? 1u : 0u) - (off < -band && frames > 1u ? 1u : 0u);
    if (!playing || fill < take) {
        if (playing) {
            playing = 0;
            atomic_fetch_add(&gaps, 1u);
        }
        atomic_store(&out, at);
        memset(pcm, 0, (size_t)frames * 4u);
        return;
    }
    for (uint32_t i = 0; i < frames; i++) { /* `take` frames over the block's `frames` */
        const uint64_t pos = (uint64_t)i * take * 65536u / frames;
        const uint32_t k = (uint32_t)(pos >> 16), next = k + 1u < fill ? k + 1u : k;
        const int32_t f = (int32_t)(pos & 0xFFFFu);
        for (int side = 0; side < 2; side++) {
            const int32_t a = ring[((at + k) % RING) * 2 + side], b = ring[((at + next) % RING) * 2 + side];
            pcm[i * 2 + side] = (int16_t)(a + ((b - a) * f) / 65536);
        }
    }
    atomic_store(&out, at + take);
}

uint32_t sound_gaps(void)
{
    return atomic_load(&gaps);
}

uint32_t sound_level(void)
{
    return atomic_load(&level_frames);
}
