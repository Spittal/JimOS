# The drum channel's dynamic envelope (T2 in drum mode)

> **Moved (2026-12-09, E283; ADR 0020, section 3).** The four settings are no longer the shell's bank, sent to a
> `JIM_FLAG_DRUM_ENV` source as `JIM_EVENT_VOICE`. They are the drum channel's **expression**: the core's state
> behind the `expression` service, which a drum (the type `drum`) reads (`jim_expression_reader`,
> `jim_drum_env_follow`) and an expression module shows on T2. The page is `modules/drumstyle` (the core's
> `drum_env_page.c` is gone). The per-hit work is still `jim/dsp/drum_env.h`, as below. The service:
> docs/modules.md, "The services", `expression`.

**Status:** built (2026-12-06, the drum-envelope lane, E163). Parent: [m5-voice.md](m5-voice.md), whose T2 design
this follows. The owner's request (2026-12-06): "create a drum envelope like the original firmware does."

## What the guide says (OP-1 guide v2.2, `local/datasheets/adi/op-1-manual-v2-2-479248.pdf`; PDF pages 13-14)

- **6.1:** in drum mode T1 is the drum engine, **T2 the dynamic envelope**, T3 the effect, T4 the LFO.
- **6.4:** "specially designed for short drum sounds. set the attack level with blue encoder, mid part level with green
  encoder, release level with [white] encoder and use the orange encoder to adjust the region." The drawing: a point
  low at the left, a curve up to a flat part between two vertical lines (in the middle third), a curve down to a point
  at the right end.
- Nothing more: no ranges, no curves, no word on what "region" moves. The community key list (op1hacks) says the same
  four words. The rest below is ours.

## The design

As the synth's T2 (m5-voice.md): **the host owns the settings, the engine runs the DSP.**
- **The host keeps the four settings** for the drum channel (a bank beside the voice banks in `os.c`), sends them as
  `JIM_EVENT_VOICE` (params 0-3) to a source with the new flag `JIM_FLAG_DRUM_ENV` (all four after it is put, each
  again when turned), shows T2's page for it, and keeps the bank with the sound (`DENV` chunk) and in the live setup.
  So the envelope survives an engine change (drumsynth to drum sampler and back), like the synth's.
- **The engine applies it** in its own per-voice gain, at its control tick, in one pass: the drum sampler's gain ramp
  (target = envelope x level x fade) and the drumsynth's decay ramp both already step every 16 frames and ramp
  between, so the envelope is one more multiply a tick per voice, nothing per sample.
- **Why a new flag, not `JIM_FLAG_VOICE`:** the shared voice is a melodic synth's (notes, ADSR, play modes); a drum
  engine's hits are one-shots of their own length. The flag says "give me the drum bank", and the bank's meaning
  follows from it. A module never has both (the host checks `JIM_FLAG_VOICE` first).
- **Why `JIM_EVENT_VOICE`, not a new event:** it already means "a setting of the T2 bank, `param` and Q15 `value`";
  the flag says which bank. Engines that don't take the flag never get it.

## The settings (Q15 0..Q15_MAX from the host's 0..100 grid)

| # | Encoder | Name | Meaning | Initial |
|---|---|---|---|---|
| 0 | blue | attack | the level at the hit's start, 0..100 % (linear amplitude) | 100 % |
| 1 | green | middle | the plateau's level ("mid part level") | 100 % |
| 2 | white | release | the level at the hit's end, held after it | 100 % |
| 3 | orange | region | where the plateau sits: its start 0..2/3 of the hit, its width a third | 50 (a third to two thirds, as drawn) |

**Defaults are transparent:** with all three levels at 100 % the shape is "flat" and the engines skip the multiply,
so their output is bit-identical to before (the golden hashes stay).

## The exact semantics (`jim/dsp/drum_env.h`)

Positions over a hit are Q16 (65536 = the hit's length). From the settings:
- `p0 = (region * 43691) >> 15` (0..43689), `p1 = p0 + 21845` (a third), `k_rise = 2^31 / p0` (0 when p0 = 0),
  `k_fall = 2^31 / (65536 - p1)`.
- The level at phase `phi` (uint32, Q32 over the hit), `x = phi >> 16`:
  - `x < p0`: `u = (x * k_rise) >> 16`, `c = ((32768 - u)^2) >> 15`, `level = mid + (((attack - mid) * c) >> 15)`
  - `p0 <= x < p1`: `level = mid`
  - `x >= p1`: `u = ((x - p1) * k_fall) >> 16`, `c` as above, `level = release + (((mid - release) * c) >> 15)`
  - `phi == 0xFFFFFFFF` (the hit's length has passed): `level = release`.
  So each curve leaves its first level steeply and lands on the next with a flat tangent: (1 - u)^2, as drawn.
- A hit of `L` output frames ticked every `T` frames: `step = floor(0xFFFFFFFF / L) * T` (saturating to 0xFFFFFFFF;
  `L = 0`: 0xFFFFFFFF). Tick n uses `phi = min(n * step, 0xFFFFFFFF)`: the level, then the phase moves on.
- The engine multiplies its per-voice target by the level (`q31_mul_q15`) at each tick and ramps to it over the tick,
  as it does now, so the output doesn't depend on the block size.

What `L` is, per engine:
- **Drum sampler:** the part's length at its playback rate: `L = (frames << 10) / (speed_q16 >> 6)`, the speed from
  the head's step (pitch -12..+12 semitones: 0.5..2). One pass of the part; in loop mode the release level holds after
  it, in gate mode the key's release still ends the hit.
- **Drumsynth:** its decay time to -60 dB (the decay control's T60, 10 ms .. 2 s). The voice still ends where it did.

## The page (T2 in drum mode)

Our own drawing in the UI kit's style (voice_page.c): the curve over the hit, the rise in blue (attack), the plateau
in green (middle), the fall in white (release), the plateau's two edges as orange lines; below, the four names and
values ("100%", region as the plateau's span "33-67%"). Help: the four names and one note. Shift does nothing here.
Recorded with `jim_ui_note` ("drumenv.attack" ...) for `expect ui`.

## Cost and memory

- Per voice per tick (16 frames): the level (a compare, at most one 32-bit multiply and three 16x16 ones) and one
  `q31_mul_q15`; flat, only the phase moves. Measured (E163, simulator cycles, eight voices): flat +1.3 % (drumsynth)
  and +2.3 % (drum sampler), shaped +4.2 % and +9.2 %, each about 0.5 % of the audio budget.
- State: 8 bytes a voice (phase, step) and 20 for the shape: the drum role's fast share grows from 1120 to 1216 bytes
  (core/os/src/memory.c, docs/memory.md).

## Tests

- `tests/test_drum_env.c`: the level against a 64-bit reference for every region and a sweep of phases and levels;
  the ends (attack at phase 0, middle on the plateau, release after the end); monotonic segments; the step's
  saturation; then both engines: default settings bit-identical to no events at all, non-default shapes change the
  output as drawn (an attack of 0 starts silent, a release of 0 ends silent), block-size invariance with a shape.
- The engines' own goldens unchanged.
- `tests/ui/drum_env.jss`: drum mode, T2, turning each encoder, help; goldens looked at.
- `test_sound_format.c`: the `DENV` chunk round trip.

## Device check (Platform lane)

`jimos do "press drum; press t2; turn enc1 -100; down c4; wait 300; up c4"` and a screenshot: the curve starts at the
bottom; the kick fades in. Then `turn enc1 100` back: the kick as before.
