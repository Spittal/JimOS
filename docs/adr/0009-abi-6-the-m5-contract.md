# ADR 0009: ABI 6, the M5 contract

**Status:** accepted 2026-12-02 with the owner's answers (below); frozen in
module.h. From the six M5 lanes' plans (`docs/plans/m5-*.md` on each `lane/*`
branch). A change after the freeze means ABI 7.

## The owner's answers (2026-12-02)

- The preset browser: a blue click after auditioning keeps the last preset, as
  stock. Save new and delete, automatic names; renaming later.
- **Samples live in a library, apart from sounds** (as the OP-XY does): a
  recording is a file of its own, a sound names the sample it plays.
- Polyphony 8. Sample lengths 12 s (synth) and 24 s (drum). Tempo 40-300 BPM,
  the click to every output. Constant-power pan.
- **Album is one simple recorder:** one recording, no sides.
- An effect keeps its mix where its own page puts it (orange, as stock); the
  effects list shows it where `listed` says (white), as the drive and the EQ.
- **No master out:** T4 is the modulators in every mode, the master's too.
- **The sample library is browsed from the mic key** (as the OP-XY does): a
  `library` module in the input slot, beside mic and line in. It plays a chosen
  sample into the input channel, so the sampler can sample it and the tape
  record it; an orange click loads it straight into the sampler on screen.
  The storage under it stays a core service (Sampler lane builds the module).

## Context

M5 ("pretty much stock parity", docs/plans/m5-stock-parity.md) fans out to six
module lanes. Each listed what it needs that ABI 5 (ADR 0007, its amendments)
doesn't give. This is one version that covers all of them, so the lanes build
on something that won't move. The host services behind it are built by the
Platform lane, some by the lanes themselves in files they own (below).

## The contract (core/engine/include/jim/module.h)

### Kinds

| Kind | New | What it is | Lane |
|---|---|---|---|
| `SYNTH`, `EFFECT`, `INPUT`, `TAPE` | | as ABI 5; `TAPE` is "multitrack" | |
| `NOTE` | yes | takes notes, gives notes; no audio (a sequencer, an arpeggiator) | Time |
| `MODULATOR` | yes | gives an offset a host routes to a parameter (an LFO) | Effects |
| `MIXER` | yes | mixes the multitrack's tracks and the live sound | Mix |
| `RECORDER` | yes | records the master after its effects (one recording) | Mix |
| `CLOCK` | yes | owns the tempo (BPM, the click); one at a time | Time |

### Flags (`uint32_t flags`)

- `JIM_FLAG_VOICE`: a synth that plays the shared voice (`jim/dsp/voice.h`):
  the host keeps its voice bank and shows it on T2 (Voice).
- `JIM_FLAG_INPUT`: a source that hears the platform's input: `process` gets
  the input as `in_*` whether or not the mic key monitors it (Sampler).
- `JIM_FLAG_TAIL`: runs on silence while its channel's source is off, so a
  tail isn't cut (Effects: delay, reverb).

### Parameters

- `choices[p]` in the descriptor: a parameter that is a choice (a play mode,
  a shape) names its choices, null-terminated; the host turns one choice a
  detent and shows the name. (Not in `jim_param_info`, so a module's
  `{ "cutoff", 1000 }` stays as short as it is.)

### Events

- `NOTE_ON` and `NOTE_OFF` carry shift in `param` bit 0 (endless stores a note
  with shift + a key).
- `VOICE`: the voice bank's setting `param` (0-7), `value` Q15. All 8 after
  `init`, each again when turned.
- `BEND`: `value` signed Q15, -1..+1 of the bend range (shift + left/right).
- `STOP`: all notes off, now (a note effect turned off, swapped or removed; a
  source after a note effect goes). The host also releases any note it
  forwarded and never saw end.
- **Timing:** the host delivers an event at its frame inside the block,
  splitting `process` there (module.h promised this; ABI 5's host delivered at
  the block's start). Modules don't change.

### Configuration (`jim_module_config`)

- `const jim_clock *clock`: the host's clock, read-only, updated between
  blocks; null until a clock slot exists.
  ```c
  typedef struct jim_clock {
      uint32_t tick;                /* JIM_PPQN (96) a beat, at the block's first frame */
      uint32_t tick_fraction;       /* how far into that tick, 0..2^32-1 */
      uint32_t frames_per_tick_q16; /* frames a tick, Q16.16: the next tick is (1 - fraction) of it away */
      uint16_t bpm_x100;
      uint8_t beats_per_bar;
      uint8_t running;              /* the transport plays */
  } jim_clock;
  ```
  Tick boundaries inside a block need only multiplies (Time's rule: no
  division in the audio path). The delay's and the LFO's sync read it too.
- `jim_clock *clock_out`: for a `CLOCK` module only (null for every other):
  it sets `bpm_x100`, `beats_per_bar` and `running`; the host counts the
  ticks.
- `void *audio_scratch; uint32_t audio_scratch_bytes`: fast memory valid only
  inside `process`, shared, not kept (Effects: the reverb's bursts, 612 B; at
  least 1 KB given).
- `uint8_t tracks`: for a `MIXER`, how many tracks the multitrack declares.
- `const jim_samples *samples`: the sample library, for main-loop code only
  (`idle`, `background`, `load`): `count()`, `name(i)`, `read(i, into, max)`
  (16-bit mono into the module's memory, bytes read or -1). The `library`
  input module uses it; a sampler never needs it (the host fills its `bulk`).

### Optional entries

- **State, for presets** (Presets, Sampler, Time, Mix):
  `uint16_t state_version;`
  `uint32_t (*save)(const void *state, void *out, uint32_t max);` what the
  host's values don't hold, 0 for nothing; main loop, reads state like `draw`;
  returns 0 while recording.
  `int (*load)(void *state, const void *in, uint32_t bytes, uint16_t version);`
  0, or -1 to refuse; called only on a state outside the audio graph, after
  `init`.
  `uint32_t (*bulk_used)(const void *state);` how many bytes at `bulk`'s start
  hold its sample (16-bit mono 44.1 kHz little-endian). **The sample library**
  (the owner): on saving a sound, the host writes a new recording to the
  library (`samples/sample 01.wav`) and the sound keeps only its name; on
  loading, the host fills `bulk` from the library first, then calls `load`.
  Modules never see files. A sample loaded with no saved state (from the
  library straight into a sampler): the host calls `load(state, NULL,
  sample_bytes, 0)` (the Sampler lane's reading, 2026-12-02).
- **Factory presets** (Presets): `const jim_module_preset *presets; uint8_t
  preset_count;` with `{ name (12 characters), values[8] q15, state, state_bytes }`.
- **Note effects** (Time): `uint32_t (*notes)(void *state, uint32_t frames,
  jim_event *out, uint32_t max);` once a chunk before its channel's source:
  up to `max` (`JIM_NOTES_MAX`, 16) events sorted by `frame`, each an offset
  into the chunk. Notes played reach it through `handle_event`.
- **Modulators** (Effects): `q15 (*modulate)(void *state, uint32_t frames);`
  advance, return the offset (depth applied). Params 2 and 3 belong to the
  host: the target (slot, parameter), drawn and kept by it.
- **Tracks** (Mix): `uint8_t tracks` (a multitrack's mono tracks) and
  `void (*process_tracks)(void *state, const q31 *in_l, const q31 *in_r,
  q31 *const *tracks, uint32_t count, q31 *out_l, q31 *out_r, uint32_t
  frames);` A multitrack writes `tracks`; a mixer reads them and the live sum
  and writes `out`. `process` stays: a multitrack's sums its tracks, for a
  host without a mixer.
- **Pages** (Sampler): `const jim_controls *(*controls)(const void *state);`
  the controls of the page now shown (params, taps, endless, help,
  key_help), read by the host for labels and help; null: the descriptor's.
- **Background work** (Mix: the recorder to storage): `void (*background)(void
  *state);` every main-loop pass, screen shown or not; short.

### Rules

- In synth and drum modes the number keys 1-8 are the shell's sound keys
  (Presets): a synth or drum module may not claim `S1`-`S8` (refused).
- Shift + mic stays the shell's (mic or line); a module may claim the plain
  mic key (Sampler).

## The host (not the contract)

| Service | Who builds it |
|---|---|
| A channel's source chosen at run time, from an **instrument catalogue**, with its state and bulk from the arenas, the old one freed once the audio path lets go | Platform |
| Exact-frame events; the note place before each synth and drum source; modulator routing (every 32 frames, base + offsets, master's pool then the channel's); the mixer and recorder units; `TAIL` and `INPUT` | Platform |
| **Memory:** the unit has 64 MB of SDRAM (TE-BOOT's `EBIU_SDBCTL` 0x25: EBSZ 010, HRM table 7-5); JimOS maps 44 MB. The ~20 MB above the RAM-run loader (0x02C10000) becomes a second slow arena: samplers, album, delay, reverb. The simulator's slow arena matches what the unit gives | Platform |
| **Storage** (`jim_store_list/read/write/remove`, then streams): host files in the simulator (each session starts empty), an SDRAM store on the unit until NAND's review (gone at restart), NAND after it (SAFETY.md S3, the owner's approval) | Platform |
| The tick counting (`core/os/src/clock.c`) | Time |
| The tempo key, the sequencer key, the T2 voice page (`core/os/src/voice_page.c`) | Time, Voice, with Platform's hooks in os.c |
| Sounds and the browser (`core/os/src/sound.c`, `browser.c`), `jim_ui_columns` | Presets |
| Shared DSP: `jim/dsp/voice.h` (Voice), a sample reader (Sampler), `jim/dsp/ring.h` (Effects) | each lane, its own file |
| The tape's tracks out (`process_tracks`) | Mix, in `modules/tape` |
| The simulator: `--input FILE.wav`, `store put`, `expect store` | Platform |

## Keys

| Key | Synth | Drum | Tape | Mixer |
|---|---|---|---|---|
| T1 | sound | sound | tracks | mixer (levels, pans; again: the next bank) |
| T2 | voice (envelope, play mode) | - | - | the master's first EQ |
| T3 | effects (shift: list) | effects | - | master effects (shift: list) |
| T4 | modulators (shift: list) | modulators | - | the master's modulators, the global pool (shift: list) |
| 1-8 | sounds (shift: browser) | sounds | tape keys | - |

The tempo key: the clock's page (pressed again: tap). The sequencer key: the
channel's note effect on and off (shift: the list). COM: the recorder (one
recording of the master).

## Consequences

- One contract version for all of M5; the lanes stop waiting once it's in
  module.h and the host has stubs that refuse what isn't built yet.
- module.h grows by about 12 fields; every existing module still builds
  (designated initialisers), and ABI 5 modules are refused, as always.
- The audio path does more per block (event splitting, the note place,
  modulators); each comes with a benchmark (bench_os_audio).

## The host as built (2026-12-03, the Platform lane)

All of the host's half above is in `core/os` (audio.c, os.c) and both platforms; `tests/test_graph.c` and
`tests/ui/m5_pages.jss` exercise it. Where it differs from the plan, and why:

- **Units and places.** Three more units, each only a place 0 (`JIM_UNIT_MIXER`, `JIM_UNIT_RECORDER`,
  `JIM_UNIT_CLOCK`; slots of the same names). The synth's and the drum's note effect is `JIM_NOTE_PLACE`, each
  channel's and the master's modulators `JIM_MOD_PLACE` + 0..3. `jim_os_put(unit, place, module)` puts or empties
  any of them (and a unit's place 0, through `jim_os_set_source`); effects are still inserted.
- **The order of a chunk** (64 frames): the clock published; the modulators (the master's, then the channels');
  the input channel's sound (its module's, run whether heard or not, so a sampler hears the library; or the
  platform's input); the channels, a `JIM_FLAG_INPUT` source hearing that sound and the note effect's notes
  delivered at their frames (the source's process split there); the multitrack, which with a mixer gives its
  tracks and the mixer mixes them in; the master's effects; the click (the owner: every output); the recorder; the
  clock advanced.
- **Modulation every chunk (64 frames), not every 32.** The offset is applied between chunks, like every other
  event; 32 would split every source in two. At 689 Hz into a module's own glide it is as smooth. A target's base
  is the last PARAM it was sent (the player's), so turning a modulated control moves the centre.
- **A tail** (`JIM_FLAG_TAIL`) keeps a silent channel's inserts running on silence; without one they stop as
  before.
- **A note effect turned off** gets `STOP`, then its notes() once more with 0 frames: what it gives (its
  note-offs) reaches the source at the next chunk's start.
- **The recorder takes what slow memory there is**, leaving 6 MB for samplers and effects (the ABI allows less
  than asked): about 45 s on the unit, whose slow arena also holds the 6 MB file store.
  *Amended 2026-12-05 (E142):* **8 MB** left. A sampler (1 MB), a drum sampler (2 MB) and the library (2 MB) together
  are 5.2 MB, and a sample taken leaves its old copy's hole a while (the new one is read before the old one goes):
  in 6 MB the drum sampler got no memory at all once the library was in. The recorder's ring is 2 MB shorter (its
  "room" in the simulator 1:22.8 to 1:10.9); the album still streams to storage past it.
- **The library is an input source,** not a fixed slot: with it in the input slot the live input isn't heard, so
  shift + mic steps mic, line, then each input module in the catalogue. Its orange click's request reaches the
  core through the platform (`jim_os_take_sample`), which alone knows the library module. *Superseded 2026-12-05:*
  an action, `TAKE_SAMPLE` with the sample's id (ADR 0012's amendment); the platform knows no module.
- **Pages over a mode** (os.c's `over`): T2 the voice bank; the sequencer key's note effect, shift + it the
  list; the tempo key; COM; T4 and shift + T4. A mode key leaves any of them; T1 and T3 too. The mixer key's main
  page is the mixer (T1), its effects T3.
- **The voice bank is kept per channel** for now, sent whole whenever a source with `JIM_FLAG_VOICE` arrives; per
  sound with the Presets format is next.
- **Cost** (Blackfin simulator, bench_os_audio): the core's own per-frame overhead with one channel heard rose
  from 9.9 to 15.0 cycles a frame (0.06% of the budget): the clock, the modulator pass, the tail checks.

### Amendment (2026-12-09, E285): the tracks and the album are services

`process_tracks`, `jim_module_config.tracks` (the count) and `.album` (the window), and the flags `JIM_FLAG_TRACKS`,
`JIM_FLAG_ALBUM` and `JIM_FLAG_LIVE_LOAD` are gone. A multitrack and a mixer read the tracks service's state in
their plain `process()` (`count`, `lent`, `track[]`: the same buffers, the same bits out), a recorder the album
service's (ADR 0020; docs/modules.md, "The services"). What this record says of `process_tracks` below and above
holds for `process()` with the tracks lent.

### Amendment (2026-12-03): JIM_EVENT_SHOWN, and the multitrack's live sound

For the owner's record preview (the stock's: on the tape's page you hear what will be recorded), two additions that
leave every ABI 6 module working unchanged:
- **`JIM_EVENT_SHOWN` (10):** the host tells a module when its page comes on screen (`value` 1) and goes (0).
  Modules already ignore event types they don't know; ABI 6 stays.
- **`process_tracks`' `out_*` for a multitrack:** the host passes the live buffers (in place) and a multitrack writes
  the live sound it lets through there; a multitrack that ignores them leaves the live sound as it was.
The tape uses both: on its page it lets the live sound through at its record level, and its meter (the live sound
after that level) is drawn under the lanes.

### Amendment (2026-12-03): the unit's motion (M7)

The owner: "expose accelerometer as something a module can use" (M7, the whole hardware). Additions that leave
every ABI 6 module working unchanged:
- **`JIM_FLAG_MOTION` (0x8):** a module asks for the unit's motion.
- **`config.motion`** (`const jim_motion *`, the config's last field): the accelerometer's last reading, `x_mg`,
  `y_mg` and `z_mg` in milli-g (lying flat, z about +1000), and `readings`, which changes with each new value (0:
  none yet). The host updates it in the main loop, about 10 times a second on the OP-1.
  - Given only to a module with the flag (null otherwise, and null on a platform without one).
  - Readable anywhere, `process()` included.
- **The host asks the platform (`jim_hal_motion`) only while a module with the flag is loaded.** Asking keeps the
  OP-1 reading its accelerometer every 100 ms, and each read blocks the main loop briefly (E92).
- **In the simulator**, `tilt X Y Z` sets what the accelerometer reads; `tilt none` removes it.

JimOS ships no module that uses it yet; the stock firmware's G-force LFO is the obvious first.

### Amendment (2026-12-03): a sample's size (M7)

The owner: "show the sample size in the browser and let the user make dumb idiot mistakes". `jim_samples` gains
`bytes(index)`, the file's size (0 past the end), at the struct's end. A module built before it still works; a host
before it leaves it null, and the library then shows no size. The library module shows each sample's size in its list
("53 kB", "1.4 MB"); loaded and playing stay visible through its waveform and playhead.

### Amendment (2026-12-03): the input's gain (M7)

The owner: "input gain, yes on the sample page for sure". `config.input_gain` (`jim_input_gain *`, the config's last
field), for a module with `JIM_FLAG_INPUT`:
- the module writes `half_db` (-48 to +80: -24 to +40 dB);
- the host applies it in the main loop through `jim_hal_input_gain` and writes back `applied`.

One value for every input module (there is one input). On the OP-1 the codec's analog stage goes as near as it can,
and the rest is digital, before the core hears the input, so meters show the level after gain:
- line in: the PGA, both channels, 1.5 dB steps (-34.5 to +33 dB), DS BF52xC Rev.A p17;
- the mic: its boost, 0, +20 or +40 dB, p18.

The allowlist gains those register values, citing the data sheet. The simulator applies the gain to its input file.
The samplers' sampling page gets the control next.
