# M5, Voice lane: the envelope and play mode

> **Note (2026-12-12).** `bench_engine` is removed (E404): the shared voice alone is `bench_voice`, an instrument's cost is `jimos module bench`. The figures below stand as measured then.

> **Moved (2026-12-09, E283; ADR 0020, section 3).** The voice bank is no longer the shell's, sent to the synth as
> `JIM_EVENT_VOICE` under `JIM_FLAG_VOICE`. It is the synth channel's **expression**: the core's state behind the
> `expression` service, which an instrument reads (`jim_expression_reader`, `jim_voices_follow`) and an expression
> module shows on T2. The page this plan describes is `modules/playstyle` (the core's `voice_page.c` is gone). The
> per-note work is still `jim/dsp/voice.h`, as below. The service: docs/modules.md, "The services", `expression`.

**Status:** Phase 1, the plan (2026-12-02). No code yet. Parent: [m5-stock-parity.md](m5-stock-parity.md).

Every melodic synth gets the same amp envelope (ADSR) and play mode (poly, mono, legato, unison; glide; pitch bend),
as on the stock OP-1. `sub` and `sine` use it now, the Sampler lane's synth sampler later.

## What the guide says (OP-1 guide v2.2, `local/datasheets/adi/op-1-manual-v2-2-479248.pdf`; PDF page numbers)

- **p. 8, 5.1:** a sound is four modules under T1-T4: T1 the engine, **T2 the envelope**, T3 the effect, T4 the LFO.
- **p. 9, 5.2:** shift + T1 changes the engine and *keeps the envelope*, the effect and the LFO.
- **p. 9, 5.3:** T2 shows an ADSR drawing: blue attack, green decay, white sustain, orange release.
- **p. 9, 5.4:** hold shift on the envelope screen for play mode: poly, mono, legato or unison, and portamento.
  The screen reads `PLAYMODE POLY` / `PORTAMENTO 01`.
- **p. 10, 5.6:** the LFO can move "any synthesizer engine, envelope or effect parameter".
- **p. 45, 14.4:** in synth mode, shift + left/right is pitch bend down/up.
- **p. 52, 16.4:** an example sound: "play mode: mono, portamento: 60".
- The guide gives no ranges or curves. The teardown (docs/research/stock_firmware_teardown.md, l. 315) found a
  factory patch's `"adsr"` key holding **8 numbers** (`[64,12352,10239,3008,2048,64,4000,4000]`). That fits four
  envelope values plus four play-mode values, but the mapping is unverified. Polyphony is "commonly cited" as
  6 voices (l. 323); Opus's docs say the OS plays six voices and applies the T2 envelope around each.

In JimOS, T1 is the sound and T3 the effects (ADR 0008). T2 and T4 are free. This plan takes **T2**, as stock does;
T4 stays for the LFO (Effects lane).

## The design choice

**Chosen: (b) for the controls, (a) for the DSP.** The host owns the eight voice settings and their page (T2), like
stock. Each engine runs the shared voice code (`jim/dsp/voice.h`, in `jim_dsp`) inside its own `process`.

Why the host owns the settings:
- **They don't fit in the module's 8 parameters.** The ADSR is 4 and play mode 4 more. `sub` already uses its four
  encoders for its sound.
- **They outlive an engine change** (p. 9, 5.2). If the host keeps them, swapping the engine keeps them.
- **Same page, same names, same help on every engine.** Presets store them once per sound (the stock patch's
  `adsr` array), and the LFO aims at them as the "envelope" group (p. 10).

Why the engine runs the DSP, not the host:
- **One pass, not two.** `sub`'s last pass already multiplies by a per-sample gain ramp (envelope × velocity ×
  pan). If the host applied the envelope to each voice's output, it would need a buffer and a load, multiply and
  store per sample per voice: about 4-6 cycles a sample a voice more (an estimate, about 3%), and a per-voice
  contract.
- **A small contract change.** Host-rendered voices (Opus's model: `voice` state, `note_on`, `render` per voice,
  `finished`) would change the module ABI for every lane at freeze time. This needs one flag and two event types
  (below).
- **The engine keeps what it shares with the gate.** `sub`'s filter envelope, its control tick and its
  block-size invariance (the absolute 32-frame grid) stay the engine's.
- **An engine can still opt out.** Without the flag, an engine gets no T2 page and handles notes itself. The
  drumsynth stays as it is, and so does drum mode's dynamic envelope (p. 14, 6.4: the Sampler lane's).

**Rejected:**
- **(a) alone:** each engine exposes the envelope through its own parameters. It runs out of encoders, and
  presets and the LFO would see a different envelope in every engine.
- **(b) alone:** the host renders each voice and applies the envelope. The costs are above.

## The voice settings (the T2 bank)

The core defines these in `jim/dsp/voice.h`, not the module: one table of names, initial values and formatting.
Values arrive as Q15, 0..Q15_MAX, like parameters; the screen steps 0..100.

| # | Encoder | Name | Range and curve | Initial |
|---|---|---|---|---|
| 0 | blue | attack | 1 ms .. 10 s, exponential in the knob (×10⁴ over the travel); linear rise | 5 ms |
| 1 | green | decay | 5 ms .. 10 s to −60 dB (exponential fall to sustain) | 2.4 s (τ 350 ms) |
| 2 | white | sustain | 0..100 %, linear amplitude | 70 % |
| 3 | orange | release | 5 ms .. 10 s to −60 dB (exponential); ends at −80 dB, the voice goes idle | 1.7 s (τ 250 ms) |
| 4 | shift blue | play mode | poly / mono / legato / unison (four steps) | poly |
| 5 | shift green | glide | off, then 5 ms .. 2 s (time constant, exponential in the knob) | off |
| 6 | shift white | unison | detune 0..50 cents across the stack; stereo spread follows it, 0..100 % | 15 cents |
| 7 | shift orange | bend range | 0..24 semitones, whole steps | 2 |

Initial values: `sub`'s current amp envelope, so it sounds the same before the owner tunes it.

**Curves.** Attack is linear and decay and release exponential, as `jim/dsp/env.h` does now. Shown times are to
−60 dB, so "1 s" sounds like a second. The knob maps to the tick constants by a generated 129-point table
(`tools/gen_tables.py`), linear interpolation between points. Neighbouring points differ by a factor of about 1.075,
so interpolation errs by less than 0.1 % in time. That table plus interpolation is the exact definition (AGENTS.md).

**Play modes:**
- **Poly:** the engine's voices (16 in `sub` and `sine`). A note uses a free voice. With none free, it steals the
  oldest *released* voice, then the oldest held one; today `sub` steals the oldest of any. The same note pressed
  again while its voice releases reuses that voice. Glide in poly: each new voice glides from the last note played
  (open question 3).
- **Mono:** one voice, last-note priority. The library keeps a stack of held notes (16; the 24 keys can't
  overflow it in practice, and the oldest is dropped if they do). A new note retriggers the envelope from its
  current level (`env.h` already does this without a click). Releasing returns to the newest note still held, and
  retriggers.
- **Legato:** as mono, but a note played while another is held changes pitch (gliding if glide is on) without
  retriggering.
- **Unison:** mono, with a stack of 4 voices on the one note (open question 2), detuned symmetrically at
  −1, −⅓, +⅓, +1 × detune, and panned the same way × spread. The level is scaled by ½ so the stack sounds about as
  loud as one voice.
- **Glide:** one pole in the pitch domain: per tick, pitch += (target − pitch) × coef, and it snaps within
  1/256 semitone. It takes about the same time whatever the interval: analog-style portamento.
- **Bend:** the host sends a signed Q15 position. The voice smooths it (one pole, about 10 ms) so steps don't zip,
  and adds position × range to every voice's pitch.

## The library (`core/dsp`, `jim/dsp/voice.h`, Voice lane)

Engines link only `jim_dsp` (AGENTS.md), so it lives there. Everything is freestanding, fixed point, with no 64-bit
multiplies:
- **`jim_voice_settings`:** the eight values decoded into tick constants (the envelope shape, mode, glide coefficient,
  detune, spread, bend range). `jim_voice_set(settings, index, q15)` is called from `handle_event`.
- **`jim_voice`:** the per-voice part an engine embeds in its own voice struct. It holds the envelope (`jim_adsr`,
  8 bytes), current and target pitch (1/65536 semitone, 8), increment (4), age (4), note, held and flags (4),
  unison offset (4) and pan (4): **about 36 bytes**. `sub` already has the envelope, age, note, held and pan, so it
  grows about 16 bytes a voice.
- **`jim_voice_pool`:** the shared part. The held-note stack, last pitch, bend and its smoothing, the next age:
  about 40 bytes.
- **Note handling:** `jim_voice_note_on/off(pool, voices, stride, count, settings, note, velocity)` returns which
  voices to start (with a "retrigger" or "legato" flag) or release. The engine sets up its oscillators for those
  and nothing else.
- **`jim_voice_tick(voice, pool, settings)`:** once per control tick. Advances the envelope, glide and bend, and
  returns the level. The voice's increment is recomputed only when its pitch moved.
- **New primitive `jim_pitch_increment(int32_t pitch)`** (1/256 semitone to a phase increment): the existing note
  table times a 256-point fraction table 2^(k/3072). It gets exact semantics, edge tests and a sweep of every input
  against a 64-bit reference. The Sampler lane will want it for its pitch too.
- **`jim_blep_norm` without a division:** while gliding or bending, `jim_blep_norm_for` divides every tick for
  every voice. A reciprocal from the same pitch tables avoids that (cost below).
- **Cold helpers** for the T2 page: `jim_voice_format(index, value, buf, n)` ("120 ms", "mono", "+2 st") and the
  ADSR curve's points, for whoever draws the page.

**Porting:**
- **`sub`:** `amp_shape` becomes the settings' shape, `allocate_voice` and the note handling become the
  library's, and the pitch goes through the tick. Its filter envelope stays its own (open question 8).
- **`sine`:** attack and release move to T2, freeing two encoders (open question 7). Its fast path stays: a
  sustaining voice has a zero step.
- Both golden hashes change on purpose: rendered, listened to, inspected with `audio_stats.py`, and explained in
  the commit.

## CPU and memory

Measured now (`bench_engine`, simulator cycles, 32-frame blocks; budget 290,249 cycles a block):

| | cycles/sample/voice | block mean | note-on |
|---|---|---|---|
| `sub`, 16 voices sustaining | 151.7 | 77,627 (26.7 %) | ≈ 1,530 per note-on (102,108 worst incl. 16 note-ons) |
| `sub`, 4 voices sustaining | 153.6 | 19,654 (6.8 %) | |
| `sine`, 16 voices | 14.5 sustain, 29.0 attack | 7,402 | ≈ 724 |

Estimated additions (instruction counts, to be measured):
- **Envelope tick:** `sub` already ticks its amp ADSR, so nothing new. `sine` moves from a per-sample ramp to a
  per-tick target and step: about 20 cycles a tick, 0.6 a sample.
- **Glide or bend moving**, per voice per tick:
  - one multiply and a table lookup, about 30 cycles, about 1 a sample;
  - `jim_blep_norm_for` twice (`sub` has two oscillators): about 250 cycles each by E9's note-on figures, about
    **16 a sample (+10 %)** if done naively. With the table reciprocal, under 2 a sample. Target: gliding costs
    `sub` ≤ +3 %.
- **Unison** is 4 voices: `sub` held4, 6.8 % of the budget. Poly with 16 voices is the worst case, as now.
- **Memory:** `sub`'s state grows from 1.9 KB to about 2.2 KB (16 × 16 bytes plus the pool). Tables: 129 × 2
  (attack and coefficient) × 4 bytes plus 256 × 4 for pitch fractions, about 2 KB of L1 data. A budget item for
  the Platform lane (docs/parallel.md, budgets).

## The page and help (T2)

- **T2 in synth mode** opens the voice page when the synth module has the flag. Shift + T2 does nothing yet.
- **The page:** the ADSR as a curve in the stock layout (p. 9), its four segments in the encoders' colours, and the
  four bars with their formatted values.
- **Holding shift** shows play mode instead (the module ABI's shift layer, as stock holds shift for it): the mode as
  a word, glide, unison and bend range, each with its value.
- **Help** is built by the host from the bank's names, as for any module (ui-kit.md): "attack / ⇧ play mode",
  "decay / ⇧ glide", "sustain / ⇧ unison", "release / ⇧ bend range". One note: "⇧ + arrows: bend". No "blue: attack"
  lines.
- **Recorded with the UI kit** (`jim_ui_note`), so `expect ui` sees the values.

## Needs from the core and the module contract

1. **A capability flag:** `jim_module.flags` (new member, ABI 6), with the bit `JIM_MODULE_VOICE` meaning "this
   synth plays the shared voice: give it the T2 bank and page". The kind can't say it, because the drumsynth is
   synth-kind too. One member for future capability bits beats a second special-purpose field.
2. **The voice bank: 8 host-kept values per sound, outside the module's 8 parameters.**
   - **Event:** `JIM_EVENT_VOICE` (new type), `param` 0-7, `value` Q15.
   - **When:** all 8 are sent after `init` (like parameters), and each one again when turned.
   - **Definition:** names, initial values and formatting come from `jim/dsp/voice.h`, not the descriptor.
   - **Lifetime:** kept per sound across an engine change (p. 9), saved and loaded with the sound's preset (Presets
     lane: one more array of 8).
3. **Pitch bend:** `JIM_EVENT_BEND` (new type), `value` signed Q15 (−1..+1 of the bend range). The shell sends it
   from shift + left/right while held, springing back on release (p. 45). Arrows without shift stay the octave.
   MIDI and a bender LFO later.
4. **The shell's T2:** in synth mode, for a flagged module, T2 shows the voice page and the encoders turn the bank
   (shift: its second layer), with help built from the bank's names. The Voice lane writes the page's drawing; it
   needs a file it may own in `core/os` or `core/ui` (say `core/os/src/voice_page.c`), or the Platform lane takes a
   patch.
5. **Stepped values:** play mode has four choices. On a 0..100 bar that is 25 detents per choice. The page should
   step one detent per choice and show a word. The core can do that for the voice bank alone, since it knows the
   table. A general `steps` field in `jim_param_info` would also serve the Sampler's play modes and the LFO's
   shapes; take it if it costs nothing more at the freeze.
6. **Modulation addressing** (signal-flow.md stages 2-3): a target is (unit, place, **bank**, parameter), so the LFO
   can reach the envelope (p. 10). Bank 0 is the module's parameters, bank 1 the voice bank.
7. **L1 data:** about 2 KB of tables, and about 300 bytes more state for `sub`, in the budgets.

Not needed: velocity (the keyboard's fixed 100 is fine for now), a new layer rule (engines already link `jim_dsp`),
or any change to `process`.

## Tests

- **Primitives** (`tests/`, host and Blackfin simulator, bit-exact):
  - `jim_pitch_increment`: a sweep of every pitch from 0 to 127 × 256 against the 64-bit reference, the ends,
    and monotonicity;
  - the envelope tables: monotonic, the ends, and measured times (attack reaches full scale, decay and release
    reach −60 dB) within 2 % of the formula across the knob;
  - the no-division `jim_blep_norm` against `jim_blep_norm_for` for every pitch.
- **Allocator** (unit tests on note sequences):
  - poly stealing order, and the same note reusing its voice;
  - mono: last-note priority, return to a held note, stack overflow;
  - legato: no retrigger;
  - unison: count, symmetric detune and pan;
  - glide reaches and snaps to its target;
  - bend, smoothed and ranged;
  - all 16 keys down, then up, then nothing left sounding.
- **Engines:**
  - `sub` and `sine` with new goldens (render, listen, `audio_stats.py`), and block-size invariance (7, 32, 64)
    in every mode;
  - new scenarios `mono-glide`, `legato`, `unison`, `bend` in `scenarios/`.
- **UI** (`tests/ui/voice.jss`): T2 opens the page; turning each encoder; shift shows play mode; help; goldens
  looked at.
- **Bench** (`bench_engine`): `sub` held4 in poly against unison, and 16 voices gliding with bend moving. Figures
  go in an experiment entry, with the number reserved on `main`.
- **Device check** (Platform lane): `jimos do "press t2; turn enc4 -20; down c4; wait 300; up c4"`, then the log
  and the screenshot.

## Order (Phase 2, after the contract freeze)

1. Build the primitives (`jim_pitch_increment`, envelope tables, norm without a division) with their tests. None
   of this needs the contract.
2. Build `voice.h` (settings, pool, voice, tick) and its allocator tests.
3. Port `sub`, then `sine`, with new goldens and the bench.
4. Once the contract has the flag and the events: the T2 page with the Platform lane, then UI sessions.
5. Write the experiment entry, run `scripts/check.sh --device`, and merge.

## Open questions for the owner

1. **The shift layer:** stock has only play mode and portamento. Is it OK to add unison (detune and spread on one
   knob) and bend range on white and orange?
2. **Unison stack:** a fixed 4 voices, or the white knob's low end choosing 2-8?
3. **Glide:** in poly, glide from the last note played, or no glide in poly? In legato, only between overlapping
   notes (fingered)?
4. **Glide's feel:** constant time (one pole, analog) or constant rate (semitones a second)?
5. **Bend:** shift + arrows springs back on release, as a wheel does? Default range 2 semitones or 12? A ramp
   while held (about 100 ms to full)?
6. **Polyphony:** keep 16 (`sub`'s budget allows it), or 6 like stock?
7. **`sine`:** with attack and release on T2, what goes on its free encoders, or does it keep only level?
8. **`sub`'s filter envelope:** keep its own fixed shape, or follow the T2 envelope's times?
9. **Ranges:** attack 1 ms-10 s, decay and release 5 ms-10 s, sustain linear. Good, or sustain in dB?
