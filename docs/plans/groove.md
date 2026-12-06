# Groove and the new tempo page

**Status:** built 2026-12-05 in the simulator (`lane/metronome-ui`); ADR 0014. A device check is still to do (below).

The owner (2026-12-05): make the metronome "much better and more beautiful", after the OP-XY; groove includes
velocity, so it belongs to the clock, with accents; sequencers play it; orange is groove ("I don't care too much
about pitch").

## The reference

The OP-XY guide v1.2, section 11 ("tempo", teenage.engineering/guides/op-xy/tempo), read 2026-12-05. Four
encoders: tempo, groove type, groove amount ("clockwise past the center line to add swing and counter clockwise to add
shuffle"), metronome volume (click: on and off). Grooves change "the timing of notes recorded in the sequencer, as well
as the velocity of those notes", some with "a slight randomisation". The guide says nothing of how the page looks;
the page below is JimOS's own, and so are the grooves and their names.

The OP-1's conventions still hold where JimOS had them (the OP-1 guide 10.1-10.3, p. 32): blue the tempo, shift + blue
fine, the tempo key again taps, play starts the click.

## The page

| Where | What |
|---|---|
| top left | the tempo heard, huge (its tenth smaller); flashes on the bar's first beat; under it "set N / tape speed" when the tape's speed moves it, or a dot a tap while tapping |
| top right | the bar: a tile a beat, the first marked; the beat playing lit (yellow the first, white the others) and fading over the beat |
| under it | the song's groove over this bar: a mark a sixteenth, moved by its timing, as tall as its velocity (beats bright); the playhead sweeping over it |
| status | click on / click: play / click off |
| bottom | four cards, an encoder each, in its colour: tempo (where in 40-300), meter (a pip a beat), click (its level, a staircase; "off" at the bottom), groove (the amount, the groove's name) |

## The controls

| Control | Does |
|---|---|
| blue | tempo, a BPM a detent; shift + blue a tenth |
| green | the meter, 2/4 to 7/4 |
| white | the click's level; all the way down, off |
| orange | the groove's amount: the middle none, right the groove, left its opposite |
| shift + orange | the groove: swing 16, swing 8, laid back, accent, human |
| tempo key on the page | tap the tempo |
| play / stop | the transport, and the click with it |

## The grooves (at 100; `core/dsp/src/groove.c`)

Ticks late over two beats of sixteenths (24 ticks a sixteenth), and the velocity scale (/128):

| Groove | Timing | Velocity |
|---|---|---|
| swing 16 | the "e" and "a" 8 late (2:1) | 128 112 124 112 |
| swing 8 | the off eighth and its "a" 16 late (2:1 eighths) | 128 108 118 104 |
| laid back | 0 2 4 2, then 6 3 5 3 (the backbeat most) | 124 108 116 108, the 2nd beat 128 |
| accent | none | 128 64 96 64, the 2nd beat 120 |
| human | up to 6 late, seeded by the sixteenth | up to 24 softer |

Left of the middle: the mirror (swing 16 at -100 holds the beat and the "&" back by 8, the "e" and "a" on time).

## For a module that plays steps

```c
#include "jim/dsp/groove.h"
/* init */   s->groove = config->state ? &config->state->groove : NULL; s->hit.scale = JIM_GROOVE_UNITY;
/* a step due on tick T (from jim_tick_read) */
if (due && !jim_groove_push(&s->queued, s->groove, T, clock->beats_per_bar, &s->hit)) {
    play_step(...);          /* the queue was full: now */
}
while (jim_groove_take(&s->queued, T, &s->hit)) {
    play_step(...);          /* its velocity: jim_groove_velocity(v, s->hit) */
}
/* start and stop: jim_groove_clear(&s->queued) */
```

`engines/endless` and `engines/arp` are the examples.

## Tests

- `tests/test_groove.c`: the percent and the velocity against division over every value; the place in the bar over
  ticks near 0, 2^31 and 2^32 at every meter 1-16; the tables at 0, 50, 100, -100, clamped, unknown; human the same
  each time and in bounds; the queue's order.
- `test_arp`, `test_endless`: grooved notes at their exact frames and velocities, the same at chunks of 64, 7 and 1;
  amount 0 the same as before (the old goldens unchanged).
- `test_state`: `SET_GROOVE` in the reducer. `test_metronome`: orange and shift + orange ask for it, both in one block.
- `tests/ui/groove.jss`: the page, its goldens, the groove kept when the page is left.

## Still to do

- **Device check** (the Platform lane): the tempo page at 120 BPM with endless playing 1/16 and swing 16 at +100;
  record to tape: the "e" and "a" 8 ticks (about 21 ms) after the grid, the click on it. `jimos screenshot` of the
  page while playing; its redraw cost while animating (`jimos log` cpu).
- The groove saved with the project, once project state is stored.
- More grooves, and a groove per track if the owner wants one.
