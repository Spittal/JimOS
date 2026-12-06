# ADR 0014: Groove, the song's feel, in the core

**Status:** accepted 2026-12-05 (the owner). Built on `lane/metronome-ui`; the plan and its details:
[docs/plans/groove.md](../plans/groove.md).

## Context

The owner (2026-12-05), redoing the tempo page after the OP-XY's: the OP-XY's tempo page has grooves, "swing and
shuffle" that move "the timing of notes recorded in the sequencer, as well as the velocity of those notes" (the OP-XY
guide v1.2, section 11.2). The owner: groove includes velocity, so it is the clock's business; accents are part of
it; every sequencer should play it, and synths and drums should honour the velocity.

JimOS had swing only inside each sequencer (endless's and the arp's own, on their own grid from their own start). Two
sequencers couldn't share a feel, and nothing touched velocity.

## Decision

1. **The groove is the song's, in the core's state** (ADR 0012's rule: shared because others read it). An ABI 7
   amendment appends `jim_groove groove` to `jim_state`; it is set with `JIM_ACTION_SET_GROOVE`
   (`JIM_GROOVE_ACTION(type, amount)`). The core resolves it into a table, and publishes it each chunk.
2. **A groove is timing and velocity over two beats of sixteenths**, plus an optional seeded jitter ("human"). An
   accent is a groove that moves only velocity. Five to start, JimOS's own: swing 16, swing 8, laid back, accent,
   human.
3. **The amount is -100..100.** 0 changes nothing at all (bit for bit the same notes). Past the middle one way the
   groove; the other way its mirror: the other steps held back and the weak steps made strong. **Nothing is played
   early**, so a sequencer never has to look ahead; the opposite feel comes from delaying the other steps.
4. **A step's place is its tick on the song's clock** (its sixteenth, the beat's place in the bar), not a sequencer's
   own count, so sequencers started at different moments groove together.
5. **The arithmetic is in `core/dsp` (`jim/dsp/groove.h`)**, shared by every module that plays steps: the lookup
   (`jim_groove_at`), the velocity (`jim_groove_velocity`) and a queue that holds steps back without reordering them
   (`jim_groove_queue`). No division (the reducer runs on the audio path). Exact semantics in the header, checked
   against division in `tests/test_groove.c`.
6. **Sequencers play it; sound modules need nothing new.** Endless and the arp hold each step back by its delay and
   scale its velocity. Every synth and drum already scales by velocity (sub, sine, sampler, drumsynth, drumsampler).
   The keyboard keeps a fixed velocity and isn't grooved: it is played live.
7. **The tempo page sets it** (the metronome): orange the amount, shift + orange the groove. The page draws the core's
   table, so it shows what the sequencers will play. The click stays straight, a reference to hear the groove
   against; the click's pitch control gave its encoder up (fixed at C6, the bar's first an octave up).

## Consequences

- A module that plays steps (a future sequencer, a drum machine) reads `config->state->groove` and calls
  `jim_groove_push` / `jim_groove_take` around its steps. Leaving it out means it plays straight.
- The state grows by 20 bytes, copied once a chunk.
- A delay is under a sixteenth (23 ticks at most), so a groove never pushes a step past the next sixteenth.
- The groove isn't saved with a project yet: it starts at none, like the tempo, until project state is stored.
- Endless's and the arp's own swing stay: they swing their own grid, the groove the song's. Both together add.
