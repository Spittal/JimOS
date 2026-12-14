# M5, the Mix lane: the mixer and album

> **Note (2026-12-12).** `bench_mixer` and `bench_recorder` are removed (E404): their cost is `jimos module bench modules/mixer` and `modules/recorder`. The figures below stand as measured then.

> **Moved (2026-12-09).** `process_tracks` is gone: a tape and a mixer use their plain `process()` and reach the
> tracks through the tracks service, the recorder the album through the album service (E285; docs/modules.md,
> "The services"). Mixer mode's T2 is no longer the EQ: it is the type `master`, empty until the owner
> chooses one, and the EQ is an effect as any other (E300).

**Status:** plan 2026-12-02 (phase 1 of [m5-stock-parity.md](m5-stock-parity.md)); building against
ABI 6 ([ADR 0009](https://github.com/Spittal/JimOS/issues/9)).

**The owner's answers (ADR 0009) override the plan below where they differ:**
- **No master out.** Mixer mode's T4 is the master's modulators, so the mixer has no T4 page.
- **The recorder makes one simple recording,** with no sides A and B: `recording.wav` in the simulator.
- **Pan is constant power,** normalised to the centre: unity at the centre and +3 dB hard over, so the
  defaults stay bit-exact.
- **SDRAM is 64 MB.** The recorder's RAM buffer comes from the Platform lane's second slow arena
  (~20 MB); the tape keeps its 31 MB.

**Built:**
- `modules/tape`'s `process_tracks` and `tracks` = 8 (test_tape: the tracks' sum equals `process`,
  frame for frame);
- `modules/mixer` (test_mixer, bench_mixer);
- `modules/recorder` (test_recorder, bench_recorder): one recording, T1 record, T2 play, T3 stop
  (again: to the start), blue and green move the playhead, white trims the recording, orange sets the
  playback level. In simulator cycles: recording 90 cycles a frame (9 ‰), playing 53 (5 ‰). The
  unit's figure depends on SDRAM, so it needs the unit's meters.

**The host's hooks (the Platform lane's), as the mixer uses them:**
- **Init and track count:** init the mixer with `config.tracks` = the multitrack's `tracks`, and
  re-init it when the multitrack changes.
- **Each chunk:** call the multitrack's `process_tracks` with the live sum as `in` and the track
  buffers (`tracks` of them, chunk-long Q31). Then call the mixer's `process_tracks` with the same
  live sum, those buffers, and `out` (in place on the live buffers is fine).
- **With no mixer:** call the multitrack's `process` as today.
- **Controls:** all 8 are endless. Turns arrive as `JIM_EVENT_TURN`, and the mixer keeps its own
  values: read labels and help from `controls()`, which changes with the bank.
- **Keys and drawing:**
  - deliver T1 (`keys`) to the mixer when T1 is pressed while its page is shown: the next bank;
  - draw with `draw`, and redraw while `animating` (the meters);
  - `save`/`load` hold the levels, pans and bank (`state_version` 1).

**The host's hooks for the recorder:**
- **Where it runs:** in place after the master's effects (`in` is the master, `out` is the master
  plus its playback), and before a headphones-only click.
- **Memory:** its `bulk` (`bulk_size` 16 MB, so it takes what the slow arena has, ~14 MB, about 83 s).
- **Keys:** the COM key shows its page and delivers T1-T3. Draw with `draw`, and redraw while
  `animating`.
- **Writing the file:**
  - `bulk_used()` is 0 while recording. Otherwise it is the recording's bytes at `bulk`'s start:
    interleaved stereo 16-bit frames, little-endian.
  - When it turns nonzero, write them as a stereo 16-bit 44.1 kHz WAV, `recording.wav`, with what `save()` gives
    in a chunk inside it (since 2026-12-12 a recording is its WAV: no file beside it; `core/os/src/album.c`).
- **At start:** fill `bulk` from `recording.wav`, `load()` the saved state if the file holds one, and give the
  length and the name from the file through the album service.
- It never calls storage, and needs no `background()`.

Scope:
- **The mixer:** a module in a mixer slot. Each multitrack track's level and pan, the master's EQ and
  effects reached from its mode, the master's balance.
- **Album:** a recorder module that records the master, after its effects, to side A or B, and plays
  it back.

The reference is the OP-1 guide v2.2 (`local/datasheets/adi/op-1-manual-v2-2-479248.pdf`). Pages are
the PDF's: mixer p. 29-31 (§9), backing up p. 28 (§8.14), album and COM p. 39 (§13.1-13.2). Behaviour
only. None of TE's code or art (ADR 0005).

## What the guide says

**Mixer mode (§9.1, p. 29).** The mixer key, then T1-T4:
- **T1, the mixer (§9.3, p. 30).** It "transforms the four tape tracks into one stereo signal". Blue,
  green, white and orange set tracks 1-4's levels, 0-99; shift + the same encoder their pan (an arc
  over each track's number).
- **T2, EQ (§9.4, p. 30).** A master EQ on the mixed-down signal: blue low, green mid, white high,
  orange the amount (fully counter-clockwise: "clean").
- **T3, master effect (§9.5, p. 30-31).** The synth and drum effects, "modified for stereo". T3 again
  toggles it; shift + T3 opens the browser.
- **T4, master out (§9.6, p. 31).** Balance left and right (shift: both), drive and its release, meters.
- **Sound path (§9.2, p. 29):** shift + mixer.

**Album (§13.1, p. 39).** "Mix down all four tracks from tape into stereo files."
- It records "directly from master out", so EQ, the master effect and drive are in it. The synth can be
  played on top.
- Two sides, A and B, each 6 minutes. They survive power-off. Recording a side again overwrites it.
- **Keys:** T1 record, T2 play, T3 stop, T4 side. The workflow: T1, switch to tape and press play,
  come back and press stop. Album keeps recording whatever mode is on screen.
- The album key is the COM key. Shift + it opens COM mode (§13.2).
- **Files (§8.14, p. 28):** disk mode shows `album/sideA.aif` and `sideB.aif`. The tape's
  `tape/track_N.aif` files have no mix in them, so the guide says to record to album for a final mix.

## The JimOS version

**Mixer mode** (the mixer key: today it shows the master's effects list, E100). T1-T4 keep the stock
meaning:

| Key | Page | Owner |
|---|---|---|
| T1 | **tracks:** the mixer slot's page | the mixer module |
| T2 | **EQ:** the first EQ in the master's chain (`modules/eq`); with none, an empty state pointing at T3's list | host (as T3) |
| T3 | **master effects:** today's master page and effects list (ADR 0008, E100), unchanged | host |
| T4 | **master out:** the mixer module's second page: balance L and R (shift: both), the output meters | the mixer module |

- **Drive** stays an effect in the master's chain, as in signal-flow.md. JimOS's EQ has six bands and a
  mix (E96, E97). The master's EQ is that effect, not a new 3-band one, so T2 is just a shortcut to it.
- The mode opens on the page shown last, T1 the first time.

**The tracks page, from 2026-12-04** (the owner: one track at a time): the number keys 1–8 choose a track, left and
right step through them (T1–T4 stay the mixer key's pages; choosing tracks with them was tried and taken out the same
day). Blue is the chosen track's level, green its pan; white
and orange are kept for the effects sends. A strip a track: its number (the chosen one orange), a meter in its tape
lane's colour after its level, the level a tick across it (blue on the chosen track) with its number beside it while
turned, the pan a mark on a line. (E350 moved them: orange the level, white the pan, blue and green the sends.)

**Stereo pairs** (E353): two tape tracks the tape links (the tracks service's `stereo`) play hard left and right, the
odd track left and the even right, each at its level. Orange on either moves both levels together; white is the
pair's balance (kept as the odd track's pan): centred, both sides at their level; turned, the far side falls linearly
to nothing at the end. The two strips are lit together, joined under their numbers, one balance line across both,
"l" and "r" at its ends. The sends stay each track's.

**The tracks page, as first built.**
- **Encoders:** blue, green, white and orange set four tracks' levels. Shift + the same encoder sets
  their pan, as stock.
- **Banks:** the multitrack declares its track count (8 for our tape), so tracks come in banks of four.
  T1 again moves to the next bank (1-4, 5-8, ...), as the tape's shift + T reaches 5-8. A multitrack with
  one or two tracks has a single bank, and its unused encoders do nothing.
- **The screen** shows every track at once, as the tape shows eight lanes: a level bar and its 0-99
  number, a pan arc, a peak meter (kept in the mixer's state as it runs), the active bank outlined in
  the encoder colours. **Superseded 2026-12-04** (below).
- **Levels:** 0-99. The top is unity, as the tape's out level is today. Owner question below.
- **Pan:** a balance law. Centre is unity on both sides, and panning only lowers the far side, so a mix
  left at its defaults sounds like today's tape. Constant power is the alternative.
- **Live sound:** the channels that are playing pass at unity, as on stock: the mixer sets track levels
  only.
- Not stock, not now: mute and solo, per-track EQ or effects. Per-track effects belong in a replacement
  mixer (signal-flow.md, "Noted for later"). Eight 6-band EQs wouldn't fit the CPU anyway.
- The sound-path page (shift + mixer) is adopted in signal-flow.md. It reads the whole graph, so it is
  the host's, later.

**Album.** A recorder module (roadmap.md: "Recorder (COM)") on the COM key (`JIM_KEY_USB`, free in
os.c today). Shift + COM stays reserved for a COM mode.
- **Keys, as stock:** T1 record, T2 play, T3 stop, T4 side A/B. Recording overwrites the side, as
  stock. While a side records, T4 does nothing.
- **Recording** captures the master after its effects, whatever mode is on screen. When the side's
  memory fills, it stops and says "side full".
- **Playback** goes to the output after the recorder's capture point, so playing a side never records
  into itself. Recording stops playback.
- **Encoders** (ABI 5 needs names for 0-3; ours, the guide has none): blue position (endless, moves
  the playhead when stopped), green side (endless, a detent flips it), white record trim (unity),
  orange playback level.
- **The screen:** both sides as waveform overviews (a peak per column, kept in state while recording,
  so nothing scans SDRAM to draw), the playhead and time, REC/PLAY/STOP. A turntable later, for fun.
- **Format:** stereo 16-bit at 44.1 kHz, rounded and saturated from Q31, as the tape is 16-bit.
  Dither later.
- **Export:** a WAV per side (`album/side_a.wav`, roadmap.md's "plain WAV"), or stock's `sideA.aif`.
  Owner question.

## Where the mixer sits in the slot graph

Today (audio.c): channels → the tape, which hears them and writes **live + Σ tracks** in place, at
16 bits → the master's effects. There is no mixer and no recorder unit.

**The choice: a separate mixer slot, not levels inside the tape.**
- **Levels inside the tape** would need no ABI. But every multitrack would rebuild its own mixer, the
  mixer couldn't be replaced, and the tape's memos would own the mix. It contradicts signal-flow.md's
  mixer slot.
- **A mixer slot** needs the multitrack to hand over its tracks separately. That is the "needs" list
  below.

**The order of a chunk, after this:**
1. Channels → live sum (L, R), Q31, as now.
2. **The multitrack** gets the live sum as its input, to record and bounce. It writes **one mono Q31
   buffer per declared track** and no longer passes the live sound through.
3. **The mixer** takes the N track buffers and the live sum, and writes stereo:
   `out = live + Σ pan(level · track)`.
   - With no mixer loaded, the host sums the tracks at centre and unity, which is today's sound.
4. The master's effects, in place.
5. **The recorder** captures this, then adds its playback, in place.
6. The click is added after the recorder, so it is never recorded (E333, the owner's decision of 2026-12-10).

**What follows from it:**
- **Track buffers:** N × 64 frames × 4 bytes. That is 2 KB of L1 for the tape's 8 tracks, and the
  unit's fast arena is 4 KB (os_main.c). The host sizes them from the declared count, never a built-in
  8. Q15 track buffers would halve that, but every other buffer in the ABI is Q31: the Platform lane's
  call.
- **The live sound is no longer cut to 16 bits by the tape.** Today the tape returns
  `sat16((l >> 16) + tape) << 16`, so with a tape loaded every session's live audio is 16-bit. After
  this it stays Q31.
  - Golden hashes with a tape loaded change on purpose. Render them, inspect them, and say why in the
    commit.
  - Tape playback should stay bit-exact at the defaults. The tape writes each track as `v · gain`
    unrounded, and the mixer sums before scaling down.
- **The tape's own levels stay in the tape:** its out level (shift + orange) and its motion fade (a
  stopped tape is silent). They come before the mixer, as a tape machine's head does.
- **Bounce:** the tape's orange click records `sum − own`, the tracks unmixed. It stays that way until
  out-to-in, the master as an input (signal-flow.md), replaces it. After that a bounce hears the mix.
- **The tape's memos** (tape.md, "Not yet": "the mixer's parameters in the memos") cross slots. They
  wait for the contract's state save and load, then snapshot the mixer through it. Not in this lane's
  first build.
- **CPU, measured in the simulator** (`bench_mixer`: eight tracks, 64-frame blocks; simulator
  cycles, compiled C):
  - **defaults, 84 cycles a frame, 9 ‰:** the exact sum;
  - **levels and pans set, 151 cycles a frame, 16 ‰:** a 16x16 multiply a side, Q14 gains;
  - **gains moving, 187 cycles a frame, 20 ‰:** the ramp.

  Mixing frame by frame cost 60-96 ‰ (and 5 ‰ was the plan's guess), so it mixes track by track
  over a 64-frame chunk. The unit's meters (ADR 0008) confirm it.

## Album's memory and storage

| | Bytes | Note |
|---|---|---|
| Stereo 16-bit | 176,400 B/s, 10.6 MB a minute | |
| A stock side, 6 min | 63.5 MB | two sides 127 MB |
| The unit's SDRAM | 64 MB (system-budget.md) | the `.bulk` region modules get is 31 MB (`op1.ld`, `bulk.h`) |
| The tape today | all 31 MB | it asks for 40 MB; 31 MB is about 6 min of mono takes in total |

Stock-length sides can't live in RAM. Three stages:

1. **RAM only (now).** The platform splits `.bulk` between the tape and the recorder, and each side gets
   half of the recorder's share.
   - Proposed: the tape 23 MB (about 4.5 min of mono takes), album 8 MB (about 23 s a side).
   - Lost at restart, like presets and samples on the unit until NAND storage (the owner's decision,
     m5-stock-parity.md).
2. **The simulator, with files.** Each side is a WAV file on the host, written as it records and read
   at start. That is what proves the format and the streaming code.
3. **NAND (after its safety review, SAFETY.md S3, and the owner's approval).**
   - A side is a sequential stream: the easiest storage case.
   - A RAM ring of a few seconds sits between the audio path and the storage writer in the main loop.
     At 176 KB/s, 4 s is 700 KB.
   - Then 6-minute sides, kept over power-off, as stock. The storage plan has to sustain about 180 KB/s
     of writes per side being recorded, plus the tape's own later.

**SDRAM traffic from the audio path:** recording adds 176 KB/s of writes to the tape's ~700 KB/s
(tape.md). E103 put DMA ahead of the core on SDRAM, so the picture shouldn't shift. Measure it on the
unit anyway (the Platform lane: this lane has no unit).

## Needs from the core and the module contract

These are for the Platform lane's next contract version and its mixer-slot work. Most needed first.

**For the mixer:**
1. **A multitrack declares its tracks.** A `uint8_t tracks` in `jim_module`, nonzero only for
   `JIM_MODULE_TAPE`. Each track is a mono Q31 signal. A stereo multitrack declares pairs.
2. **Per-track output, and a mixer kind.** One new optional callback, shared by the two kinds:
   `void (*process_tracks)(void *state, const q31 *in_l, const q31 *in_r, q31 *const *tracks, uint32_t count, q31 *out_l, q31 *out_r, uint32_t frames);`
   - A **multitrack** reads `in` (what is heard) and writes `tracks[0..count-1]`. `out` is null.
   - A **mixer**, the new kind `JIM_MODULE_MIXER`, reads `tracks` and `in` (the live sum) and writes
     `out`.
   - `process` stays required. The tape's becomes process_tracks plus a unity sum, so its tests and
     a host without a mixer keep working.
3. **A mixer unit and slot,** `JIM_UNIT_MIXER` and `JIM_SLOT_MIXER`: one module, between the
   multitrack and the master.
   - The host allocates the track buffers (count × chunk × 4 B, fast memory) when the multitrack is set.
   - With no mixer, the host sums the tracks at centre and unity.
4. **The track count reaches the mixer.** `jim_module_config.tracks` at init. When the multitrack
   changes, the host re-initialises the mixer.
5. **Mixer mode's pages.**
   - T1 shows the mixer slot's page, and T4 the same module's page too.
   - A T key the module asks for (`keys`: `JIM_MKEY_T1`, `JIM_MKEY_T4`) both shows its page and is
     delivered to it. That gives T1 again for the next bank, and T4 for master out.
   - T2 shows the master chain's first EQ. T3 is today's master effects page.
   - The mixer uses `endless` for all 8 parameters and keeps its own values, which ABI 5 already
     allows.

**For album:**

6. **A recorder kind, unit and slot,** `JIM_MODULE_RECORDER`, `JIM_UNIT_RECORDER`,
   `JIM_SLOT_RECORDER`.
   - It runs in place after the master's effects. `in` is the master, `out` is `in` plus its playback.
   - It comes before a headphones-only click.
7. **Album mode on the COM key** (`JIM_KEY_USB`). It shows the recorder's page and delivers the keys
   the recorder asks for (T1-T4). Shift + COM stays reserved.
8. **A bulk share for the recorder.** The platform gives the recorder part of `.bulk` (proposed
   8 MB) and the tape the rest. The tape already copes with less than it asks for.

**For album beyond RAM (with storage, later):**

9. **Main-loop work while off screen.** `idle()` runs only while a module's screen is shown, but album
   records in tape mode. It needs an optional `background(state)` called every main-loop tick, or a
   flag saying idle always runs. That is how it drains its ring to storage.
10. **A storage service for streams.** In the main loop only: create, write sequentially, close; open,
    read sequentially. Named files (`album/side_a.wav`). Host files in the simulator, NAND after S3.
    It must sustain about 180 KB/s.

**Wanted, not blocking:**

11. **The transport state** (the Time lane's "tempo and transport"), readable by the recorder. That
    would let album optionally start on the tape's play instead of at T1 (an owner question).
12. **State save and load** (already in the Platform lane's list) for the mixer's levels and pans, the
    album's position and side, and the tape's memos holding the mix.

## Steps (simulator first)

| # | Step |
|---|---|
| X1 | Against the contract: the tape writes tracks (`process_tracks`); the host's default sum. Tape playback bit-exact; live audio's goldens re-rendered and explained |
| X2 | `modules/mixer`: levels, pans, banks, peaks; its tracks and out pages; mixer mode's T1-T4 |
| X3 | `modules/album`: record and play from bulk, sides, overview, "side full"; album mode on COM |
| X4 | Album in the simulator to WAV files (with the storage service) |
| X5 | Hand-off to the Platform lane: CPU and SDRAM traffic measured on the unit; the owner plays it |

## Tests

- **Mixer DSP** (`modules/mixer/tests/test_mixer.c`): every level × pan step against a 64-bit reference with
  full-scale and edge inputs and saturation; block-size invariance; a golden hash for a fixed mix; fake
  multitracks of 1, 2, 3 and 8 tracks (no 8 assumed); the defaults bit-exact against the default sum.
- **Graph** (`tests/test_graph.c`): mixer and recorder order; no mixer, the default sum; a multitrack
  swapped re-initialises the mixer with its count; the recorder's playback not captured.
- **Album** (`tests/test_album.c`): a known signal recorded and played back sample for sample; sides
  independent; re-recording overwrites; "side full"; block-size invariance; with storage, a WAV
  round-trip.
- **Sessions** (`tests/ui/mixer.jss`, `album.jss`): banks with T1, shift for pan, T2-T4; album
  recording through a change to tape mode, play, back, stop, then play; help on every page; `expect ui`
  on levels, pans and the album's time. Goldens checked by eye.
- **Bench:** a mixer entry for 8 tracks in `bench/` (simulator cycles, instruction-level); album's
  per-block cost.

## Open questions for the owner

1. **Pan law:** balance (centre unity, today's sound) or constant power (centre −3 dB)?
2. **Level curve and headroom:** 99 = unity with no boost (proposed), or unity lower with headroom
   above?
3. **The RAM split** until NAND: the tape 23 MB and album 8 MB (about 23 s a side), or another?
4. **Album's start:** at T1, as stock, or armed and started by the tape's play (needs the transport)?
5. **Album files:** `side_a.wav` (JimOS's plain WAV) or stock's `sideA.aif` names and format?
6. **Banks:** T1 again for the next four tracks, or all eight on screen with orange choosing four?
7. **T2 with no EQ on the master:** an empty state, or a master chain that starts with an EQ (mix 0,
   stock's "clean")?
8. **Live channels' level in the mixer** (not stock): leave at unity?
9. **SDRAM:** the task brief said 32 MB, system-budget.md says 64 MB, and `.bulk` is 31 MB. Can
   `.bulk` grow? (A question for the Platform lane.)
