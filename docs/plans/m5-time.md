# M5, the Time lane: tempo, the metronome, endless and the arpeggiator

**Status:** phase 1, a plan for the owner and the Platform lane (2026-12-02). No code yet.

The lane owns the metronome, `engines/endless` and `engines/arp` (m5-stock-parity.md). The reference is the
OP-1 guide v2.2 (`local/datasheets/adi/op-1-manual-v2-2-479248.pdf`); "p. N" below is the PDF's page. The
excerpt has no chapter 14 (shift), so shift combinations come from chapters 7 and 10 only.

## What the guide says, and what JimOS does

### Tempo (guide 10, p. 32-34)

- **One master tempo** "for all sequencers, tempo synced LFOs and tape" (10.1, p. 32). The screen: BPM, beats
  per second, the tape speed, the link between them, the mode.
- **Setting it:** blue turns the BPM, shift + blue fine-tunes (10.2, p. 32); or tap the tempo key several times.
- **Metronome:** orange sets the click's pitch, all the way down is off; play starts it (10.3, p. 32).
- **Modes, on green** (10.4-10.7, p. 33-34): *free* (tempo and tape speed independent, no sync), *beat match*
  (the OP-1 is the clock, MIDI sync out; white changes tape speed and tempo together; bar markers on the tape,
  one per bar of four beats), *sync* (MIDI clock in, "EXT"; arrows nudge one MIDI clock), *PO sync* (left
  channel a click).

**In JimOS (M5):**

| Control | Does |
|---|---|
| tempo key | opens the tempo page; pressed again on it: a tap (tap tempo) |
| blue turn | BPM, 1 a detent (endless: no bar, the number is shown big) |
| shift + blue turn | BPM, 0.1 a detent |
| green turn | the mode: free, beat match (sync and PO sync later: MIDI and a PO module, m4-modules.md) |
| white turn | the tape speed, beat match only: tempo and tape speed together |
| orange turn | the click: off at the bottom, then louder; shift + orange its pitch |
| play / stop | start / stop the metronome (10.3), as on the stock page |
| blue click, a mode key | leave the page |

- **The tempo page is a module's page**, so help is built from its params, taps and `key_help` like every
  other page (tempo key: "tap", play: "click on", stop: "click off").
- **Tap tempo:** the average of the last four intervals between taps. A gap over 2 s starts again. The result
  clamps to the BPM range (below). Taps reach the module between blocks, so a tap is timed to the block
  (2.9 ms on the unit, `JIM_OP1_AUDIO_HALF`): averaged over four, well under what a hand can hold.
- **The click** is a short decaying sine made in the audio path, on every beat, accented on the bar's first.
  It starts exactly on the beat's frame. Where it goes is a setting (signal-flow.md: "headphones only, or into
  the master"); see the open questions.
- **Meter:** 4/4 in M5 (the tape's bars assume it). The clock carries beats per bar, so 3/4, 7/8 and loose
  meters (signal-flow.md) need no contract change later.
- **The tape** reads its bar length from the clock instead of `JIM_TAPE_BPM` (tape.md, "Tempo"); in beat match
  its white speed and the tempo move together, as 10.5 says.

### Choosing a sequencer (guide 7.1-7.2, p. 16)

- Synth and drum mode "have their own dedicated sequencer memory and can have separate types active, even
  though only one can be played at a time" (7.1). Sequencers hold notes, not audio.
- Shift + the sequencer key opens a browser; the blue encoder chooses; the sequencer key again exits (7.2).

**In JimOS:**
- **Each of the synth and drum channels has one sequencer place** (a note effect before its source,
  signal-flow.md). Its memory is the module's state, so each channel keeps its own notes.
- **The sequencer key** (`JIM_KEY_SEQ`) in synth or drum mode: on and shows its page; pressed again on its
  page: off (notes released, the module's notes kept). With it on, the keyboard plays the sequencer, which
  plays the channel's source. Off, the keyboard plays the source as today. T1 and T3 still show the source and
  the effects; the sequencer key brings its page back.
- **Shift + the sequencer key:** the sequencers list, the JimOS way: orange scrolls, an orange click chooses
  (and turns it on), a blue click goes back without changing. The sequencer key again also leaves it (7.2).
  The list is the core's, like the effects list (ADR 0008, E100), filled from the catalogue's note effects.

### Endless (guide 7.3-7.4, p. 16-17)

- **Recording:** hold shift and play keys: each note is stored and the step moves on when the key is released.
  Hold a key and press > for a long note; shift + > inserts a rest; shift + < deletes the last note. 128
  notes at most.
- **Playing:** a key starts the sequence transposed from C (C plays the notes as recorded). Released, it stops,
  unless hold (orange, "until hold lights up") is on. Arrows change the octave while playing.
- **Controls:** blue the step length ("1/8", the time signature: at 1/16 a tape bar is 16 steps); green swing
  (50% none); white a pattern (dots; one dot: none); shift + white rotates the pattern; shift + orange the
  direction (forward, reverse, random); shift + blue crank (manual, music-box stepping).

**In JimOS** (`engines/endless`, a note effect):

| Control | Does |
|---|---|
| blue turn | step: 1/4, 1/8, 1/16, 1/32 and the triplets |
| green turn | swing, 50-75% |
| white turn | pattern (none, then patterns of dots) |
| orange turn | hold: off / on (two values, as the guide's "until hold lights up") |
| shift + blue turn | crank: endless, each detent one step (`endless` mask, JIM_EVENT_TURN) |
| shift + white turn | rotate the pattern |
| shift + orange turn | direction: forward, reverse, random |
| orange click | hold on / off (a tap: quicker than the turn) |
| shift + keyboard | store notes (the step moves on at release) |
| > while holding a key, shift + > | long note; a rest |
| shift + < | delete the last note |
| < > while playing | octave (the core's octave keys, as today) |

- The page shows the steps (notes as dots on a strip, the playing step lit), the step length, swing and hold,
  all recorded through the UI kit so sessions can `expect ui` them.
- On the drum channel the same module plays drum notes; a key starts the sequence (no transposition: open
  question).

### Arpeggiator (guide 7.13-7.14, p. 21-22)

- Hold chord notes; the arpeggio "will distribute these in time". Extra notes may be added by type.
- **Controls** (p. 22): blue time signature (1/16 default, T for triplets); green trigger mode (none, once,
  each, all, trig: "emphasis on the first note played... locked in a 4/4 pattern, good for drums"); white a
  trigger pattern (dot: a note, dash: a paused or skipped step); orange hold. Shift + blue note length, 1-64
  ticks; shift + green the type of added notes (0: octave up, 1: octave up and down, 2: +7, +9, -5, 3: 2, 4,
  5, 7, 9, ...: the page is cut there); shift + white pause or skip for dashes; shift + orange swing.

**In JimOS** (`engines/arp`, a note effect): the guide's layout as is, since each encoder already sits where
JimOS puts it. Orange click: hold on / off, as endless. Note length in ticks of the clock (96 a beat, below),
so 1-64 ticks run from a 96th to two-thirds of a beat. Types 0-3 as the guide lists them; more types only if
the owner wants them (the guide's list is cut).

## Timing

- **Today** notes from the keyboard reach a module between blocks: at the start of the next 128-frame block
  on the unit (2.9 ms; `jim_os_audio` applies its queue first). That's fine for a hand, not for a sequencer.
- **Sequencers run in the audio path.** Each 64-frame chunk (ADR 0008) a note effect is asked for the notes it
  plays in that chunk, each with its frame (0-63). The host splits the source's `process` at those frames, so
  a step starts on its exact frame: sample-accurate, the same at any block size.
- **The clock runs in the audio path too.** Ticks at 96 a beat (divides into 1/4 ... 1/32, triplets and swing
  in steps of about 2%), scheduled with integers only: frames a tick = 264,600,000 / (BPM x 100 x 96), carried as
  a whole part and a remainder (Bresenham), so there is no drift: 120.00 BPM is exactly 88,200 frames a bar,
  what the tape uses today. No 64-bit arithmetic, no division in the audio path (the main loop computes the
  whole part and remainder when the tempo changes).
- **Tempo changes** from the main loop apply at the next block. Ticks already counted stay counted, so a
  change never jumps the phase.
- **Starts:** a sequence started by a key starts at once, on the key's block, and keeps its own step grid from
  there (proposed; see the open questions for quantising to the clock while the tape rolls).
- **The main loop does none of the timing.** It only edits: notes stored in endless, the tempo, the controls.

## What I need from the core and the module contract

Concretely and minimally; this is the Time lane's input to the next contract version (ABI 6).

1. **A note-effect kind**, `JIM_MODULE_NOTE`: a module that takes notes and gives notes, no audio. Its
   `process` is unused (null); it gets one new optional function:
   `uint32_t (*notes)(void *state, uint32_t frames, jim_event *out, uint32_t max);` called once a chunk
   before its channel's source, returning up to `max` events (NOTE_ON, NOTE_OFF) sorted by `frame`, each
   `frame` an offset into the chunk (0..frames-1). `max` is a constant (`JIM_NOTES_MAX`, 16 is plenty).
2. **The host delivers those events to the channel's source at their frames**, splitting its `process` there
   (module.h's timing contract already promises this; audio.c delivers at block starts today).
3. **One note-effect place per synth and drum channel** (a unit's place before its source; a chain of them
   later, signal-flow.md), with insert, remove and swap between blocks as ADR 0008's effects, plus an on/off
   that leaves the module's state alone. While it's on, the keyboard's notes go to it instead of the source.
4. **Note events carry the shift state** (a flag in `param`, as JIM_EVENT_KEY's `note` does), so shift +
   keyboard can store notes in endless. The host stops treating shift + a key as anything else in synth and
   drum mode (nothing does today).
5. **A stop event** (`JIM_EVENT_STOP`, or ALL_NOTES_OFF) sent to a note effect when it's turned off, swapped
   or removed, and to a source after a note effect goes, so no note hangs. The host also releases any note
   the effect left on (it can see every NOTE_ON it forwarded).
6. **A shared clock the audio path keeps**, readable by every module:
   `typedef struct jim_clock { uint32_t tick; uint8_t tick_frames[4]; uint8_t ticks; uint8_t beats_per_bar;
   uint16_t bpm_x100; uint8_t running; uint8_t mode; } jim_clock;` filled before each chunk: `tick` the count
   at the chunk's first frame, `tick_frames` the frames (0-63) where new ticks start in it (one a chunk up to
   430 BPM, two up to 860), 96 ticks a beat (`JIM_PPQN`). A pointer to it in `jim_module_config` (`const jim_clock
   *clock`), valid for the module's life. Sequencers, tempo-synced LFOs (Effects lane) and the tape read it.
7. **A clock slot** (signal-flow.md, ADR 0008 stage 4): one module of a new kind `JIM_MODULE_CLOCK`, shown by
   the tempo key, whose `process` writes the click into its output (mixed in after the master, see open
   question 2) and which may set the tempo: it gets the clock writable (`jim_clock *clock_out` in its config,
   null for every other kind). The host reads `bpm_x100`, `beats_per_bar`, `running` and `mode` from it after
   each of its calls and schedules the ticks. Ours is `engines/metronome`; Link or MIDI clock can replace it.
8. **The tempo key and the sequencer key in the shell** (core/os): the tempo key shows the clock slot's page
   (its own key pressed again arrives as `JIM_MKEY_MODE`: the tap); the sequencer key toggles and shows the
   channel's note effect, shift + it the sequencers list (as the effects list). Play and stop go to the
   module on screen, as today.
9. **The tape follows the clock:** its bar length from `jim_clock` instead of `JIM_TAPE_BPM`; in beat match
   the tape's white speed and the clock's tempo move together (whoever owns `engines/tape`).
10. **State save and load** (the Presets lane's need too): endless's notes are part of a channel's sound and
    should survive a preset change and, once storage exists, a restart.

Nothing here touches hardware; no SAFETY.md rule is involved. L1: the two sequencers' `notes` and the clock
are small (a few hundred bytes of code each); the metronome's click is a sine table lookup.

## Tests

- **Host unit tests** (`tests/test_clock.c`, `test_endless.c`, `test_arp.c`):
  - the clock against a 64-bit reference: tick frames over an hour at 40, 120, 133.33 and 300 BPM, no drift;
    a tempo change keeps the tick count;
  - endless and arp: the events for a scripted input (notes, shift, arrows, hold) hashed as a golden, and
    **block-size invariance**: the same events and frames from chunks of 1, 7, 64 and a block of 512;
  - edge cases: 128 notes full, delete on empty, a rest-only sequence, random direction reproducible (the
    module's own seeded generator), swing at 50% equals none, a stop leaves no note on.
- **Audio goldens** (`jimos-render`): sub played by endless and by arp at 120 BPM, looked at and listened to
  (`audio_stats.py`); the click alone.
- **UI sessions** (`tests/ui/tempo.jss`, `endless.jss`, `arp.jss`): the tempo page, taps (virtual time makes
  them exact), the sequencer key and the list, recording and playing endless, help on each page; goldens
  looked at before committing.
- **Benchmarks** (`bench/`): the clock and each `notes` per chunk, simulator cycles (compiled code).
- **A device check** for the Platform lane at the end: a sequence at 120 BPM against the click, recorded to
  tape, its bar markers lined up, late 0.

## Order

1. With the Platform lane: the contract additions above (1-8), in ABI 6.
2. The metronome module and the tempo page, then the tape reading the clock.
3. Endless (most of the work: recording, the page).
4. The arpeggiator.
5. Device check, then the owner plays it.

## Open questions for the owner

1. **The BPM range:** 40-300, the stock range as far as I know (the guide doesn't say)?
2. **The click's destination.** The codec has one stereo output for the headphones and the speaker, so
   "headphones only" may not exist on the unit. Proposed: "not recorded" (added after the master and the
   album recorder, never into the tape) or "recorded" (into the master).
3. **Quantised starts.** While the tape rolls in beat match, should a sequence started by a key wait for the
   next step of the clock (so it lands on the tape's bars), or start at once as today's keys do? Proposed:
   wait, at most one step.
4. **Endless on drums:** a key starts the sequence untransposed, or does it transpose (which on drums means
   other sounds)? Proposed: untransposed.
5. **The sequencer key's behaviour:** proposed above (on and show; again: off). Stock behaviour isn't in the
   guide excerpt; op1emu running the stock firmware could show it (research only, SAFETY.md S6).
6. **Clock in the core or a module:** proposed a module in a clock slot (replaceable, signal-flow.md), with
   the tick scheduling in the core. The roadmap calls tempo a core service: this keeps both.
7. **Ticks for the arp's note length:** the guide's 1-64 "ticks" is unspecified; proposed 96 a beat.
