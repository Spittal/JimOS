# M5 Sampler lane: the sampler and the drum sampler

> **Note (2026-12-12).** `bench_sampler` is removed (E404; `bench_drumsampler` never existed, the drum sampler was in it): their cost is `jimos module bench modules/sampler` and `modules/drumsampler`. The figures below stand as measured then.

> **Moved (2026-12-09, E283; ADR 0020, section 3).** `JIM_FLAG_VOICE` and the host's voice bank below are the
> capability `expression` and the channel's expression now (docs/modules.md, "The services", `expression`).

**Status:** steps 1 and 2 built on `lane/sampler`, 2026-12-02, against ABI 6 (ADR 0009, which took needs 1-6 below
in its own form): `jim/dsp/sample.h` (the reader, regions, recording), `modules/sampler`, `modules/drumsampler`,
their tests and `bench/bench_sampler.c`. Simulator only; the host's side (input delivery, choosing a source, the
library) is the Platform lane's. Step 3, the `library` input module (`modules/library`), is built against `config->samples` (d7ff233). The owner's answers: 12 s and
24 s, polyphony 8, samples in a library apart from sounds. Behaviour from the OP-1 guide v2.2
(`local/datasheets/adi/op-1-manual-v2-2-479248.pdf`; page numbers are the PDF's), adapted to JimOS's controls
(ui-kit.md). None of TE's code, art or sounds (ADR 0005).

## What the guide says

- **Synth sampler:** 6 s of recording, the sample played at different pitches across the keyboard (6.2, p.13-14).
  The engine is chosen with shift + T1 (5.2, p.9). The guide has no reference page for its encoders.
- **Drum sampler:** 12 s; "record all drums in a row", then set in and out points of that recording and dedicate
  each to a key (6.2, p.13-14).
- **Laying out a kit** (6.3, p.14): press a key, then edit that key's part: blue pitch, shift + blue direction,
  green in point, shift + green fine in, white out point, shift + white fine out, orange play mode ("play to end,
  loop, play once"), shift + orange level. Shift's fine tuning and orange's two meanings again on p.46 (14.5): the
  orange graphic is an arrow for the play mode, a number for the level. Pro-tip: hold a key, lift, hold another,
  drop: the part is copied.
- **Sampling** (12.2, p.37; 12.4-12.5, p.38): with a sampler engine, the mic key starts sampling; blue chooses the
  source (line, mic, FM radio, out-to-in: 12.1, p.37); orange and white set gain and threshold; hold any key to
  sample, release to stop; then play, and (drum) adjust start and stop with the encoders.
- **Importing** (6.5, p.14): one sound file, at most 12 s, as .aif into the drum folder.
- **Saving** (5.8, p.11): a sound in slot 1-8 is held 5 s to save; lift in synth or drum mode dumps the sound to
  tape. **T2** is the envelope (5.3, p.9) and the drum's "dynamic envelope" (6.4, p.14): the Voice lane's.

## The sampler (`modules/sampler`, `org.jimos.sampler`, kind SYNTH)

One mono sample in bulk memory, played across the keyboard: C4 plays it at its own pitch (our choice, the guide
is silent), every semitone a ratio of 2^(1/12).

| Encoder | Turn | Shift + turn |
|---|---|---|
| blue | start | start, fine |
| green | end | end, fine |
| white | loop: off, forward, ping-pong | loop start (between start and end) |
| orange | tune, semitones (-24..+24) | tune, cents (-50..+50) |

All eight are endless (JIM_EVENT_TURN), as in the drumsynth: coarse and fine move one position, which the host
can't hold as two values. The module draws its own bars.

- **Taps:** orange click "sample" (opens the sampling page, as the mic key does); shift + orange click "reverse"
  (plays the whole sample backwards, a flag, not a rewrite).
- **Keys:** `JIM_MKEY_MIC` (key_help: "sample"). Shift + mic stays the core's source switch (below, need 2).
- **The envelope is T2's** (the owner, 2026-12-06; E161): the sampler plays the shared voice (`jim/dsp/voice.h`,
  `JIM_FLAG_VOICE`), as gears, belt, toad and sine do: the host's voice bank on T2 sets its attack, decay, sustain,
  release, play mode (poly, mono, legato, unison), glide, unison detune and bend range. What stays the sampler's:
  the region (start to end, or reversed), the loop, and a ONCE region's fade over its last 64 frames, so its end
  never clicks whatever the envelope. A gate that opens (a new note, mono's retrigger, a voice taken back) plays the
  region from its start again; legato only changes the pitch. A voice still audible when that happens fades to 0
  over one 16-frame step first, so the jump never clicks (at most 32 frames, 0.7 ms, late). Unison is mono (the
  sampler's output is), its four voices detuned. STOP releases (the shared voice's), as on every synth.
- **Control rate:** the shared voice's tick, 32 frames on an absolute grid, and two 16-frame gain steps in each (the
  envelope's level interpolated between ticks, the ONCE fade and the restart fade a step at a time).
- **Auto-zoom** (the owner, 2026-12-06; the drum sampler's the same, E162): turning start or end zooms the waveform:
  a coarse turn shows the region at 70 % of the width, a fine turn (shift) a window of max(region / 16, 441 frames)
  centred on the point moved, clamped to the sample. 1.5 s (66 150 frames heard) with no turn of those, or any
  other turn, tap or key, and the view goes back to the whole sample. The view eases both ways: half the distance
  per 1470 frames (33 ms) heard, landing within a frame a column. The clock is the frames process() has heard (a
  module has no other); `animating()` keeps frames coming while zoomed or easing. Columns spanning 256 frames or
  more come from the peak bytes; narrower ones from the samples themselves (min and max, in `idle()`).
- **Screen** (`draw`, JIM_COLD): the sample's waveform across the screen (each column's highest and lowest sample),
  start and end markers (blue, green), the loop region (white), a playhead per sounding voice (`animating` while
  any sounds), the tune below. `expect ui` sees `sampler.view` ("whole", or the seconds shown) and `sampler.zoom`
  (off, coarse, fine).

## The drum sampler (`modules/drumsampler`, `org.jimos.drumsampler`, kind SYNTH, the drum slot)

One recording; each of the 24 drum keys (notes 36-59, E98) plays its own part of it. A new recording is cut into
24 equal parts, one per key, in order; shift + orange click cuts it at its hits instead (onsets, found in
`idle()`). The encoders edit the key played last, as in the guide (p.14) and the drumsynth:

| Encoder | Turn | Shift + turn |
|---|---|---|
| blue | pitch (-12..+12 semitones) | direction (forward, reverse) |
| green | in point | in point, fine |
| white | out point | out point, fine |
| orange | play mode: to the end, gate (stops on release), loop while held | level |

- **Taps:** orange click "sample"; shift + orange click "cut at hits", which opens the cut page (below).
- **Cut at hits, a page of its own** (E162; the owner, 2026-12-06): the whole recording with a line where each slice
  would start, the hits found, and orange alone turning the **sensitivity**, 1-9, updating as it turns (`idle()`, from
  the peak bytes; never the audio path). A hit is a peak block that rises over the louder of the two before it (under
  12 ms) and reaches a floor under the loudest block; each step down the rise and the floor (shown in dB):

  | sensitivity | 1 | 2 | 3 | 4 | **5** | 6 | 7 | 8 | 9 |
  |---|---|---|---|---|---|---|---|---|---|
  | rise | +12 | +10 | +9 | +7 | **+6** | +5 | +4 | +3 | +2 dB |
  | floor | -6 | -9 | -12 | -15 | **-18** | -21 | -24 | -27 | -30 dB |

  5, the default, is exactly the old fixed rule (x2, 1/8 in integer arithmetic). An **orange click applies** the slices
  to the 24 keys (the keys past the last hit take the hits again); a **blue click cancels** (the confirm pop-up's pair,
  `jim_ui_confirm`), as do shift + orange click again and the mic key; cancelled, the kit is as it was. A key played
  on the page plays the slice it would get (that key's in and out points take it; cancel puts them back). No hits: apply
  leaves the kit. The sensitivity is saved with the sound (state version 2; a version 1 save loads at 5).
- **Zoom while editing** (E162; the owner, 2026-12-06; the sampler's the same numbers): turning green or white shows
  the key's part filling 70% of the width (its middle at the middle, kept inside the recording); shift's fine turn
  max(part / 16, 441 frames = 10 ms) around the point moved. 1.5 s (66150 frames) without such a turn, another control,
  another key (the same key again keeps it: trim and listen) or the cut page, and it eases back to the whole. The view
  halves its way to the target every 33 ms of audio time (the first half at once), snapping within width / 160 frames.
  The clock is the audio's frames, counted in process() (the module has no other; the tape counts its pop-up so). A
  thin line at the top shows where the view is in the whole. Columns of 256 frames or more come from the peak bytes;
  narrower ones from the samples, their highest and lowest (so a short recording's overview, too, is drawn from them);
  `idle()` works the columns out once a frame, a column a pixel, and draw() only reads them. The columns, the cut's
  slices and the kept points live in bulk after the peaks (only the main loop and the cut page's events touch them),
  so the state stays within the drum source's 1120-byte fast share (972 bytes on the Blackfin).
- **Keys:** `JIM_MKEY_MIC` "sample". Lift and drop to copy a part (p.14): an open question (ADR 0008 keeps lift
  for nothing in these modes, and 5.8 uses it to dump a sound to tape).
- **A key played again** takes its own voice back (a drum machine's habit, as the drumsynth); a short declick
  (64 frames) at every start and stop.
- **Screen:** the whole recording (zoomed while an in or out point is turned), the key's part highlighted with its in and out markers; a strip of the 24
  keys below, each key's part under it; pitch, the direction arrow, and the play mode's arrow or, with shift, the
  level as a number (p.46).

## Sampling, in both

1. The mic key or an orange click opens the **sampling page**: the input's level meter, the threshold as a line
   on it, the gain, the time left, and "hold a key to sample". The source (mic or line) is the core's, switched by
   shift + mic and shown in the status bar, as now.
   **With an input module as the input** (the library; the owner, 2026-12-05): the mic key or the orange click opens
   that module's page over the sampler instead, heard, and what it gives is the sample: the library's orange click
   loads any sample on the drive straight into the sampler (`TAKE_SAMPLE`, ADR 0012), and the page closes back to it.
   "Hold a key to sample" is only ever the mic's and the line in's. Shift + mic from either page changes the input
   and lands on the other: the library chosen, its page; the mic or line chosen, the sampling page.
   (tests/ui/sampler_input.jss, E142.)
2. On this page: **white** the threshold, **orange** the gain (digital, up to +24 dB; the guide's pair, p.38);
   **blue click** back, as everywhere.
3. **Hold any key:** recording waits for the input to cross the threshold (0: at once), then writes until the key
   is released or the memory is full, and the page closes. The sampler's start and end become the recording's;
   the drum sampler cuts it into 24.
4. Line in is stereo: recorded as the mean of left and right (mono, as the mic).

## Memory

| | Sampler | Drum sampler |
|---|---|---|
| sample | 12 s (stock 6): 1 058 400 B, 16-bit mono 44.1 kHz | 24 s (stock 12): 2 116 800 B |
| peaks | 1 byte per 256 frames at bulk's end: 2 KB | 4 KB |
| `bulk_size` | 1.03 MB | 2.07 MB |
| state (L1 when it fits) | 1344 B on the unit (E161; 808 before): 8 voices of 56 B, the shared voice (436 B), controls, a 160-column overview (high and low), the zoom; the synth source's share is 1536 | about 1 KB: 24 parts of 16 B, 8 voices, the overview |

- Positions are 32 bits: 20 bits of frame (12 s is 529 200 frames; 24 s needs 21 bits, so the drum sampler's
  position has 11 fractional bits) and the rest fraction. Linear interpolation, 16-bit difference times the
  fraction, fits 32 bits: no 64-bit multiplies, no floating point. Pitch ratios from a 2^(x/12) table in Q16.
- **The overview:** process() writes a peak byte per 256 frames while recording (one store); `idle()` reads those
  (2-4 KB, not the sample) into the state's 160 columns for `draw`. Nothing reads the whole sample in a burst.
- Shorter bulk than asked: a shorter maximum. None: the module is silent and its page says "no memory".

## CPU

Per voice per frame: advance the position, two 16-bit reads from bulk, interpolate, envelope and level, add to
both outputs: about 30 cycles in the simulator. On the unit the reads are uncached SDRAM: the tape's eight
interpolated streams cost about 17 ‰ each (E87), so a voice should cost about 15-17 ‰ there.

| | Voices | Unit estimate (‰ of audio time) |
|---|---|---|
| sampler | 8 | about 130 with all sounding; 0 idle (no voice, no work) |
| drum sampler | 8 | about 130 with all sounding; most hits are short |
| recording | | about 5: one read of the input, one 16-bit store, the peak |

That is heavy next to the sub. To try first: reading two samples per 32-bit load and keeping the second for the
next frame (most frames then read once). If that isn't enough, need 8 below. `bench/bench_sampler.c` and
`bench_drumsampler.c` give the simulator's figures (1, 4, 8 voices); the Platform lane measures the unit.
**L1 code:** each process() about 1.5 KB; together over the 2 KB that needs asking (docs/parallel.md), so the
playback kernel should be one shared copy (need 7). Drawing, help, onsets and the overview are JIM_COLD.

## What I need from the core or the module contract

1. **Input audio for a source.** Today a channel's source gets null inputs; only the input channel's sees the
   platform's input, and only while the mic key monitors it. Needed: a module flag (say
   `JIM_MODULE_FLAG_INPUT` in a new `flags` field) that makes the host pass the platform's input, the same buffers
   the input channel gets, as `in_left`/`in_right` to that source's process(), in synth and drum channels, whether
   or not the input is monitored; null when the platform has none. The kind comment ("a synth ignores its input")
   changes to match. Later sources (out-to-in, USB, FM) arrive the same way.
2. **Shift + mic stays the core's.** A module that claims `JIM_MKEY_MIC` gets the plain press (up and down); shift
   + mic still switches mic and line for everyone, so the source is one setting, shown in the status bar.
3. **Choosing a source at run time, with bulk.** The synth and drum sources are set by the platform today
   (`jim_os_set_engine` gives no bulk), and `jim_os_insert` takes effects only. Needed: set a channel's source
   from the catalogue at run time, its state from the arena and its `bulk_size` from slow memory, the old one freed
   once the audio path has passed it (as removal does). The engine browser (shift + T1, p.9) needs it too.
4. **Slow memory on the unit.** The slow arena is 2 MB and the tape's bulk takes all 31 MB (`bulk.h`). The two
   samplers need about 3.1 MB, more if sounds keep their samples in RAM until storage. Proposed: the arena grows to
   8 MB, the tape's pool shrinks by 6 MB (about 34 s of eight tracks instead of 45).
5. **Pages: controls that follow the module's page.** The sampling page turns white and orange into threshold and
   gain and has a blue click "back"; help built from the static `params`/`taps` would describe the wrong page.
   Needed: an optional `const jim_controls *(*controls)(const void *state)` returning the current page's params,
   taps, endless mask, help and key_help, read by the host for help and labels (main loop). Both pages here are
   endless, so the host keeps no values per page. (Fallback without it: the sampling page's help is wrong.)
6. **Save and load with a sound.** For the Presets lane's format:
   - `uint32_t (*save)(const void *state, void *out, uint32_t max)` and
     `int (*load)(void *state, const void *in, uint32_t bytes)`: the small part (controls, the 24 parts), under
     512 B, versioned by the module, main loop only;
   - `uint32_t (*bulk_used)(const void *state)`: how many bytes at bulk's start to keep with the sound, 16-bit
     mono 44.1 kHz little-endian (so it can leave as WAV or AIFF); on load the host fills bulk first, then calls
     load(). Save returns 0 while recording.
   Importing a file (6.5, p.14) is then the host decoding it into the same form and loading it.
7. **A shared sample reader in `core/dsp`** (the dsp lane's): 16-bit mono, linear interpolation, forward or
   reverse, a 32-bit position with a given number of fractional bits, a block at a time, with its
   sweep against a 64-bit reference. One copy in L1 serves both engines (engines can't share code).
8. **If the unit's measurement says so (not before):** faster reads of bulk from process(): a data cache over
   bulk (E101's note on `DMEM_CONTROL`), or a staging service that copies a voice's next stretch into L1 by memory
   DMA. Decided on the numbers from need 7's kernel on the unit.
9. **In the simulator (Tooling):** an input for sessions: `--input FILE.wav` (or a built-in tone) fed through
   `jim_os_audio_in`, so sampling is testable as a session; and a command that loads a WAV into a sound (need 6),
   for import.

Not needed: tempo, transport, modulation targets (later, from the LFO lane's work: start and pitch are natural
targets), velocity (exists).

## Tests

- `modules/sampler/tests/test_sampler.c`, `modules/drumsampler/tests/test_drumsampler.c`, the input a synthetic signal (a 440 Hz sine, then clicks
  for onsets) given to process():
  - golden hashes of a recorded sample played at several notes, loops and directions;
  - block-size invariance: the same output for blocks of 1, 7, 32, 64 and 128 frames, recording included;
  - pitch: +12 plays twice as fast (zero crossings), C4 bit-exact against the recording;
  - recording: the threshold waits, the length stops at the maximum, a short or absent bulk is safe;
  - edges: start after end clamps, loop start outside the region, a key played again, all voices busy, no click
    (first and last samples near zero after the declick);
  - the drum sampler: 24 equal parts, each key its part, pitch, reverse, the three play modes, level; cut at hits
    on a click track finds the clicks.
- **UI sessions** (`tests/ui/sampler.jss`, `drumsampler.jss`; need 9): open the sampling page, hold a key, see the
  waveform; edit start and end; help on both pages; goldens looked at.
- **Benchmarks:** 1, 4 and 8 voices in the Blackfin simulator; a device check (input, log lines and screen) handed
  to the Platform lane with the experiment entry.

## Built (2026-12-02)

- **Benchmarks** (Blackfin simulator, 32-frame blocks; no SDRAM model): the reader 42 cycles a frame; each sampler
  idle 1 per mille, recording 10, one voice 9, four 27-29, eight 52-55. On the unit add the SDRAM reads (E87: about
  17 per mille a stream): a device check for the Platform lane.
- **L1** (`.text`, bfin-sim -O3): sample.c 1.6 KB, sampler 2.1 KB, drum sampler 2.8 KB; drawing, menus and turns are
  JIM_COLD.
- **Differences from this plan:** every control is endless (the loop a step a detent), so both pages agree; the drum
  sampler's play modes are "to end", "gate" and "loop"; a new drum recording keeps each key's pitch, direction, mode
  and level (open question 5, as proposed).

## Order

1. The shared reader (need 7), the sampler's process() and tests against a synthetic input, before the contract
   changes.
2. Recording, the sampling page, the screen, once needs 1, 2 and 5 land; the drum sampler on the same pieces.
3. Save and load (need 6) with the Presets lane; the browser (need 3) with whoever builds it.

## Open questions for the owner

1. **Lengths:** 12 s and 24 s (twice the stock's 6 and 12), or the stock's? Memory allows more; storage doesn't
   yet.
2. **Root note:** C4 plays the sample as recorded, or the key held while sampling?
3. **The drum sampler's first cut:** 24 equal parts (proposed) or at its hits?
4. **Lift and drop in drum mode:** copy a key's part to another (p.14), dump the sound to tape (p.11), or nothing
   (ADR 0008 today)?
5. **A new recording in the drum sampler:** keep each key's pitch, direction, mode and level (proposed), resetting
   only in and out points?
6. **Line in:** mono (proposed) or stereo samples, at twice the memory and read cost?
