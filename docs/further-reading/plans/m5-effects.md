# M5: Effects and LFO (the Effects and LFO lane)

> **Note (2026-12-12).** `bench_effect` is removed (E404): an effect's cost is `jimos module bench modules/<name>`. The figures below stand as measured then.

**Status:** a plan, 2026-12-02; the owner's answers are in ADR 0009. Built: the delay, the reverb and the LFO
module (E107); the LFO's routing waits for the host.
Lane: `modules/delay`, `modules/reverb`, `modules/lfo`, their tests, benches and sessions (m5-stock-parity.md).
Guide references are pages of `local/datasheets/adi/op-1-manual-v2-2-479248.pdf` ("p54" is its 54th page).

## What the guide says

- **Effect per sound** (5.5, p10): T3 adds or toggles it; shift + T3 opens the browser. The master's effects are
  "the same effects… modified for stereo" (9.5, p30). JimOS already does this its own way (ADR 0008: any number,
  the effects list, `listed`).
- **Delay** (17.2, p54, "solid state delay"): blue size, green speed, white feedback, orange mix. "Press and hold
  shift while turning encoders for fine tuning of effects parameters".
- **Grid** (p54, "three-dimensional feedback plate"): X size, Y size, Z feedback, mix. **Spring** (p54,
  "mathematic reverb"): tone, turns, damping, send. These are the stock's two reverb-like effects.
- **LFO** (5.6, p10; chapter 15, p47-50): one per sound on T4; it can "modulate any synthesizer engine, envelope or
  effect parameter".
  - *Value* (15.5, p48): blue speed, green amount, white destination, orange destination parameter.
  - *Tremolo* (15.4, p48): shapes sine, saw, exp, square, blip on shift + orange; amounts "can have negative
    values, effectively inverting the LFO shape".
  - *Clock* (15.9, p49): "a tempo locked clock with numbers and a free running clock with hand".
  - *Free* (15.10, p50): an "F" LFO "does not retrigger on every note played"; otherwise it does.
  - The element, random, MIDI, crank and bend modes (15.2-15.8) are out of scope.

## Conventions every module here follows

- **Controls:** params 0-3 are the encoders turned, 4-7 with shift (`jim/module.h`). The shift layer holds *other*
  controls, not the stock's fine tuning; if the owner wants fine tuning, the host can own it for every module.
- **Glides:** every parameter glides per sample (one-pole, 128 samples, as the drive): the output is the same for
  every block size, and modulation arriving once a period (below) neither clicks nor zippers.
- **Fixed point:** Q31 signal through `jim/dsp/fixed.h`: `q31_soft_clip`, `q31_crossfade` (E102),
  `jim_sine_q15_at`. No 64-bit arithmetic, no floats, no heap.
- **Memory:** state is small and in L1 (under 256 B each); delay lines are `bulk` (SDRAM on the unit).
  - Since E103 SDRAM bursts are only slow, no longer a danger to the picture. So lines are read and written **in
    bursts per 16-frame sub-block**: read 16 consecutive words of each line into L1, compute, write 16 back. A row
    stays open; per-sample access would touch as many rows as there are lines (E103: scattered accesses wait for
    their row).
  - It works because every line is longer than the sub-block: a sub-block's reads never need its own writes. The
    fixed sub-block keeps buffers small (N6) and is independent of `max_frames` (512 in the OS).
- **Short bulk:** less than asked means a shorter maximum time; none means the input passes through unchanged.
- **Code placement:** draw, help and setup are `JIM_COLD`; everything `process` calls stays in L1.
- **The budget:** a 32-frame block is 290,249 cycles at 400 MHz; 1% is 2,900. Simulator figures have no SDRAM
  model, so the SDRAM side of each estimate below is a guess until measured on the unit: 10-25 cycles an uncached
  read in an open row, about 5 a posted write (E11's cache-line refill, 45 cycles for 32 bytes, bounds a burst
  from below).

## Delay (`modules/delay`, `org.jimos.delay`)

**Sound.** A stereo delay: one line per channel, a one-pole low-pass ("tone") in the feedback path,
`q31_soft_clip` in the loop (feedback near the top saturates, never runs away), mix by `q31_crossfade`. The time
glides: the read head slews to the new time with linear interpolation, so turning it bends the pitch like tape,
the stock "speed" feel (p54). A clean crossfade instead is Q2.

| Encoder | Turned | With shift |
|---|---|---|
| blue | **time**, 10 ms - 2 s, exponential | **sync**: off, 1/16, 1/8, 1/8., 1/4, 1/4., 1/2, 1 bar (N5; off until a clock exists) |
| green | **feedback**, 0 - 0.98 | **ping-pong**: 0 two plain lines; top: each line feeds the other side |
| white | **tone**: dark (about 1 kHz) to open | **wow**: a slow, small wobble of the read head |
| orange | **mix** | unused |

- **Tap:** green press is **hold**: feedback 1, the input stops entering the line, the loop repeats until pressed
  again.
- **`listed`:** blue time, green feedback, white mix.
- **Help notes:** "turning time bends the pitch, like tape"; "hold: repeats what is in the line".

**Memory.** Stereo as two rounded Q15 halves of one 32-bit word, so a frame is one SDRAM read and one write:
2 s × 44,100 × 4 B = **352,800 B** of bulk. Each pass through the clipped Q15 loop adds noise at -96 dBFS, below
the codec's floor at musical levels. The OP-1's own maximum is unknown (Q3).

**CPU, per 32-frame block.** DSP about 100-120 cycles a stereo frame (the drive, with a cubic clipper and four
glides, is 227): 3.2-3.8k. SDRAM 2 × (17 reads + 16 writes): 0.7-1k. Together **about 4-5k cycles, 1.4-1.7%**.

## Reverb (`modules/reverb`, `org.jimos.reverb`)

**Algorithm: a 4-line feedback delay network (Jot's FDN) mixed by a 4×4 Hadamard matrix.**

```
in (L+R)/2 → low cut → pre-delay → 4 allpass diffusers in series
  → FDN: 4 lines (mutually prime lengths, scaled by size), each → one-pole damping → decay gain → Hadamard → back in
  → L = a + b - c - d, R = a - b + c - d (width) → mixed with the dry
```

| Option | Lines | SDRAM accesses a frame | Multiplies a frame | Verdict |
|---|---|---|---|---|
| Freeverb (Schroeder-Moorer) | 8 combs + 4 allpasses per channel: 24 | ~48 | ~36 | too many lines; metallic when small |
| Dattorro plate (Griesinger tank) | 4 diffusers + 2 × (2 allpasses, 2 delays) | ~14, plus 14 scattered output taps | ~16 | good sound; the taps defeat bursts |
| **FDN-4, Hadamard** | 4 diffusers + pre-delay + 4 lines | 9 reads + 9 writes, all in bursts | ~14 (the matrix is adds and a shift) | **chosen** |

Why: the matrix costs no multiplies; every line is one burst per sub-block; decay is exact (each line's gain
g = 10^(-3L/(RT60·fs)), tabulated by the generator script, no logarithms at run time); one structure covers rooms to
halls, which is what "size" and "decay" mean to a player; stereo from a mono sum, as master effects are "modified
for stereo" (p30). Grid's X/Y size becomes "size", spring's damping "tone" (p54).

| Encoder | Turned | With shift |
|---|---|---|
| blue | **size**: line lengths ×0.25 to ×1, gliding | **pre-delay**, 0 - 100 ms |
| green | **decay**: RT60 0.2 - 12 s | **width**: mono to wide |
| white | **tone**: the damping corner, dark to bright | **low cut**, on the input: 20 - 500 Hz |
| orange | **mix** | unused |

- **Tap:** green press is **freeze**: decay 1, the input stops, the tail holds until pressed again.
- **`listed`:** blue size, green decay, white mix.
- **Help notes:** "a room to a hall: size, then decay"; "freeze: holds the tail".

**Memory.** The four lines about 10,000 samples at size ×1 (45-75 ms each), the diffusers about 1,000, the
pre-delay 4,410; all Q31, because the tail recirculates for seconds and 16-bit truncation there gives audible grain
and limit cycles. **About 62 KB of bulk.** If L1 can be spared, the diffusers (about 4 KB) move there first (Q5).

**CPU, per 32-frame block.** DSP about 200-250 cycles a frame: 6.4-8k. SDRAM 2 × 9 bursts of 16-17 reads and 16
writes: 3.5-8k. Together **about 10-16k cycles, 3.5-5.5%**, the costliest module in this lane.

## LFO (`modules/lfo`, `org.jimos.lfo`), once modulation exists

**Behaviour** (the stock *value* LFO, p48, with *tremolo*'s shapes):
- a phase accumulator, evaluated once per modulation period (N2);
- shapes: sine (`jim_sine_q15_at`), triangle, saw up, saw down, square, random (a held value each cycle, a hash
  of the cycle's number, so its page can draw the cycles before and after); the stock's exp and blip are Q6;
- output = shape × depth, depth bipolar as tremolo's (p48);
- retrigger: "note" restarts the phase on each note-on (N4); "free" is the stock "F" (p50), the master's default.

The owner's layout (2026-12-07, replacing the stock's 15.2/15.5 order: "shape, speed, target, value; green's click
tempo sync, shift + blue phase"):

| Encoder | Turned | Clicked | With shift |
|---|---|---|---|
| blue | **shape**, stepped | | **phase**: 0 - 360° at the start |
| green | **speed**, endless: 0.05 - 20 Hz, exponential; synced, 4 bars - 1/32, a detent each | **tempo sync** on / off | **depth**: -100% … +100%, centred |
| white | *the target's slot*: the host's (N3) | on / off (the host's) | **retrigger**: free / note |
| orange | *the target's parameter*: the host's (N3), its value as the gauge | | |

Speed is endless because one encoder steps two things, a rate and a division: the module keeps both, and its sync,
in its saved state (`save`, `load`), and shows them with `show`. Its page is the UI kit's blocks under a picture
(`visual`, docs/further-reading/plans/ui-kit.md, "Blocks"): the wave scrolling right to left past a red line, where it is now, a dot
where they cross; the shape faded at full depth behind the wave as heard; synced, the beats (dim) and bars (green)
scroll past with it. Two cycles show, more when fast (at most ten), so it never scrolls faster than about half a
cycle a frame (docs/drawing.md, style 9).

**Cost.** About 40 cycles a period. The target's `handle_event` then runs once a period: about 50 cycles for the
drive, an EQ band's redesign while it moves (E96: about 155 cycles a stereo frame). The LFO itself is under 0.1%;
what it costs its target shows on the target's meter.

## How an LFO reaches a parameter

Nothing changes in the modules being modulated.
- **The host evaluates every modulator once per period** of P frames (32 or 64, fixed, the Platform lane's choice)
  on its own timeline, so the result doesn't depend on the audio block size and goldens stay deterministic. The
  master's modulators (the global pool) go first, then each channel's.
- **The target's value** is base + Σ offsets, saturated to 0..Q15_MAX. The base is what the player set; the
  screen and presets keep it. It arrives as an ordinary `JIM_EVENT_PARAM` at the period's frame, only when it
  changed, and the module's own glide smooths the steps: at P = 32, updates at 1.4 kHz into a roughly 55 Hz
  smoother, inaudible up to the LFO's 20 Hz.
- **Targets** are (unit, place, param) and follow their place when the chain is reordered, as parameter values
  already do (E99). A removed target, or one missing from a loaded sound, keeps its link inactive and shown as
  missing (signal-flow.md's proposal). A channel's modulators reach its own places, the master's any unit's.
  Endless parameters are not targets. Several modulators on one parameter add.
- **Not now:** audio-rate modulation (per-sample buffers): ABI and CPU for FM-like uses the stock LFO doesn't have.

## What I need from the core or the module contract

- **N1. A modulator kind.** `JIM_MODULE_MODULATOR` with one new optional entry,
  `q15 (*modulate)(void *state, uint32_t frames)`: advance `frames`, return the offset (-Q15_MAX..Q15_MAX,
  the module's depth applied). No audio: `process` is null for this kind.
- **N2. Routing in the host.** Each modulator slot has a target (unit, place, param), stored with the slot and
  following its place. Every P frames the host sums the offsets onto the base value, saturates, and sends
  `JIM_EVENT_PARAM` when the value changes; the base stays the displayed and saved value. Order: the master's
  pool, then the channels'. Endless parameters refused; a missing target inactive and shown as missing.
- **N3. The target picker, drawn by the host on a modulator's page.** White chooses the slot, orange the parameter
  (stock p47-48); for the master's modulators the list includes other units ("synth / drive / tone"). In the
  contract: for `JIM_MODULE_MODULATOR`, params 2 and 3 belong to the host, their names null (an exception to the
  rule that 0-3 are named). Modulators on T4, shift + T4 their list, as the effects list (ADR 0008; the stock LFO
  is on T4, p10, p47).
- **N4. Notes to modulators.** A channel's NOTE_ON and NOTE_OFF also go to its modulators (retrigger). The
  master's get none: free only.
- **N5. Tempo.** `jim_module_config` gains `const jim_clock *clock`: host-owned, read-only for modules, updated on
  the audio path between blocks, null until the clock slot exists. Fields: `samples_per_beat` (Q16.16 frames),
  `beat` (beats since start at the block's first frame), `beat_phase` (a 32-bit fraction of a beat),
  `beats_per_bar`, `running`. The delay's sync and the LFO's sync (locked to bars, p49) need only this; without a
  clock both fall back to free time.
- **N6. Audio-path scratch.** `config->audio_scratch` and `audio_scratch_bytes`: fast memory valid only inside
  `process()`, contents not kept, shared by all modules, as `idle_scratch` is for `idle()`. The reverb's burst
  buffers need 9 × 17 × 4 = 612 B, the delay's 68 B. Without it they go on the 4 KB audio stack: then state an
  allowance per `process` instead (proposal: 768 B).
- **N7. Tails on a silent channel.** Today the input channel's inserts stop when the mic key turns monitoring off
  (`audio.c`, `channel()`): a delay's or reverb's tail is cut, and old echoes come back when it returns. Proposal:
  a channel whose source is off still runs its inserts on silence while it has any (or only for modules with a
  `has_tail` flag).
- **N8. Bulk sizes.** The delay asks 345 KB and the reverb 62 KB of the slow arena: 2 MB on the unit, 1 MB in the
  simulator. Make the simulator's 2 MB too, so it refuses what the unit refuses. Platform only; no contract change.
- **N9. Presets (for the Presets lane).** A sound saves its modulators' parameters and targets (unit, place,
  param). The effects need nothing beyond their parameters, which the host already keeps per place.
- **N10. A shared delay-line helper in `core/dsp`** (optional): `jim/dsp/ring.h`, burst read and write across the
  wrap and a linear-interpolated read, shared by the delay and the reverb (engines can't include each other).
  Until then each keeps about 30 lines of its own. Asked of whoever owns `core/dsp`.

## Tests and measurements

- **`modules/delay/tests/test_delay.c`:** an impulse returns at exactly the time set, gain feedback^n; hold stays within
  ±0.1 dB over 10 s; full-scale input at maximum feedback stays bounded, never wraps; no sample-to-sample step
  above a bound while the time glides; short bulk gives a shorter maximum, null bulk passes through; a golden hash
  of chords through it; **block-size invariance** (1, 7, 16, 32, 512 frames: identical output).
- **`modules/reverb/tests/test_reverb.c`:** measured RT60 (the -60 dB point of the energy decay) within ±15% of the setting at
  three decays; stable at maximum decay and frozen for 60 s, energy bounded; tail L/R correlation below 0.5 at
  full width, exactly 1 at zero; silence in, silence out once the tail ends; a golden hash; block-size invariance.
- **`modules/lfo/tests/test_lfo.c`:** each shape exact at 0, 90, 180 and 270°; the period in frames within one period of the
  rate; depth 0 gives 0, negative depth inverts; retrigger restarts, free doesn't; invariance to how `modulate`'s
  frames are split; with N5, sync locks to `beat` and `beat_phase`.
- **Host routing** (Platform's `test_graph`, or ours if asked): an LFO on the drive's tone changes its output;
  base + offset saturates; the target follows a reorder; a removed target goes inactive.
- **`bench/bench_effect.c`:** a bulk buffer for the delay and the reverb, and their rows (cycles a stereo frame,
  % of the budget, simulator); a row for the LFO's `modulate`.
- **A device check** for the Platform lane, written in the experiment entry: a delay and a reverb on the synth and
  the master with a chord held; the per-mille meters (E99); the effects' cost on the unit (`jimos perf capture`, E373)
  to replace the SDRAM guesses; `ppi` stays 0800.
- **Sessions in `tests/ui/`:** adding each effect and its listed bars; hold and freeze; the LFO's page. Goldens
  looked at; audio rendered with `jimos-sim --wav`, checked with `tools/audio_stats.py` and by ear.

## Order

1. The delay: needs nothing new (sync waits for N5).
2. The reverb: needs nothing new; better with N6.
3. The LFO: after N1-N4 are in the frozen contract.

Each step gets an experiment entry, its number reserved on `main`.

## Open questions for the owner

1. **Layouts:** keep the stock order, mix on orange (delay and grid, p54), or mix on white like the drive and the
   EQ? Proposed: the stock order on the page, mix listed on white.
2. **The delay's time change:** tape-like pitch bend (the stock's "speed"), as proposed, or a clean crossfade?
3. **The delay's maximum:** is 2 s (345 KB of SDRAM) enough? A synced division that doesn't fit at a slow tempo
   halves.
4. **The reverb's character:** one general room-to-hall reverb as proposed, or a plate or spring flavour like the
   stock's grid and spring? Named "reverb", or something evocative?
5. **More L1 for the reverb's diffusers** (about 4 KB)? It would save about 1-2% of the CPU, if the Platform lane
   can spare it.
6. **The LFO's shapes:** sine, triangle, both saws, square, random as proposed; add the stock's exp and blip?
7. **The LFO's defaults:** free or retriggered on each note? A bipolar depth, centred at zero?
8. **The master's pool:** where do its LFOs live? T4 in master mode is the stock's master out (p31).
