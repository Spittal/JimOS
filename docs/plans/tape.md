# The tape module (M4.7, first)

> **Moved (2026-12-09, E285).** `process_tracks` below is gone: the tape gives its tracks through the tracks
> service and uses its plain `process()` (docs/modules.md, "The services", `tracks`).

**Status:** T1–T9 built, 2026-12-02 (E86, E87, E90); T10 measured on the unit (E90), the owner's playing to come. The owner's direction: the first tape recreates the original OP-1's tape, every
feature in its guide, because it is the most demanding module and shows the platform's limits. Built from the
guide's description of behaviour (`teenage.engineering/guides/op-1/original/tape-mode`, read 2026-12-01); none of
TE's code, art or sounds (ADR 0005).

## What the guide specifies

**Encoders.**
- **Blue:** scrubs the tape. The owner wants it to feel like the OP-1's, with velocity and inertia. The guide doesn't
  describe that, so the flywheel is ours. The owner, from the instrument: while the tape plays **or records**, turning
  blue speeds it up or slows it down a little, with inertia, like a hand on the reel, **and that reaches the
  recording**: it is written at wherever the moving tape is, so played back at normal speed it comes out faster or
  slower. So the tape has one velocity, which playback, recording and the scrub all follow: playback reads at
  fractional positions, recording writes at them.
  Later (2026-12-02): "more dramatic and weighted, a fast encoder spin will move like 3 seconds, but will ramp
  downwards with inertia". So blue is a heavy flywheel: each detent kicks it by about a quarter of normal speed
  (up to 12 times normal), and drag plus a constant friction slow it, so a fast spin carries the tape about 3 s
  and comes to rest over about 1.5 s; one detent nudges it a few hundredths of a second.
- **Shift + blue:** slides the selected take along the tape, stopping where it would touch another take.
- **Green:** the loop's end. **Shift + green:** the loop's start.
- **White:** tape speed (varispeed), even while recording. **Shift + white:** speed in fixed steps.
  The owner (2026-12-03): "in semitones not multiples": white steps a semitone a detent, -12 to +12, shown as
  semitones; shift + white jumps by the musical intervals (an octave, a fifth, a fourth either way, and 0).
- **Orange:** the record level, which is also the synth's and drum's level into the tape. **Shift + orange:** the tape
  output's level, in finer steps. The record level shows by the meter under the lanes (the owner, 2026-12-03): a
  mark on the meter's scale where it puts a full-scale input, and its value in dB at the meter's end.
- **Encoder presses:** the guide gives none.

**Transport.**
- **Record + play:** recording starts on the selected track.
- **Shift + record:** rec arm. The reels stop and blue moves the tape by hand, so the pitch follows the turning speed.
- **Play:** play. **Shift + play:** reverse.
- **Stop:** stop; again, at rest at once and, while looping, at the loop's start (the owner, 2026-12-04). **Stop +
  left:** to the start. **Stop + right:** to the end of the last take.
- **Left and right:** rewind and fast forward.
- **Shift + left and right:** the head a bar back or forward, looping or not. Only while playing round a loop do they
  move the loop instead, by its length, when the pass under way ends; until then the new place shows faintly, its
  edges dashed (the owner, 2026-12-04).

**Tracks: eight** (the owner, 2026-12-01; the original has four), all shown. T1–T4 select tracks 1–4, shift + T1–T4
tracks 5–8 (a latch that flipped between the two fours was tried and taken out, 2026-12-04). Each track is mono. The
track count is a single constant.

**Speed and tempo** (the owner, 2026-12-04; ABI 7, ADR 0012): the tape's speed moves the tempo. Its speed is the
transport's rate (it posts `SET_RATE`), and the core runs the clock at the tempo times it: an octave up, the
click and the sequencers go twice as fast. The tape's bars are in tape time, so they stay on the audio they were
recorded against; the tempo page shows the tempo heard and, while the tape moves it, the one set. The tempo stays
within 40-300 BPM, so at the extremes the click stops following. The OP-1's rule: a tempo set afterwards resets the
rate to 1, and the tape reads that back as its speed (0 st): a new grid, the takes recorded before staying where they
are. The speed encoders are endless (the tape keeps its speed; shift + white steps to the next interval).

**Editing.** Takes are the unit: what one recording left.
- **Lift:** the take under the head goes to memory. It is also delete. **Shift + lift:** all eight tracks, which holding
  shift lights; drop puts each back on its own track.
- **Drop:** pastes the last lifted take at the head. It repeats, and the tape moves to the end of what was dropped.
- **Split:** splits the take at the head. **Shift + split:** joins it with the nearest take, repeatable.
- With loop points set, lift takes the region between them.

**Tape tricks**, on keys 1–8. The guide doesn't give their order; ours: 1 loop in, 2 loop out, 3 loop toggle,
4 break, 5 reverse, 6 chop, 7 memo 1, 8 memo 2.
- **Shift + loop toggle:** loop the current take.
- **Break:** the tape stops, and a loop keeps running underneath so it stays in time.
- **Chop:** a tempo-locked repeat.
- **Memo 1 and 2:** store the tape's and mixer's parameters. Holding one recalls them for as long as it is held;
  holding both crossfades between them.

**Recording.**
- What is heard goes to the tape: the synth and drums, plus the external input when the mic key turns it on (line in,
  the mic, FM radio, USB audio, or out-to-in, a bounce).
- Overdub is always on: recording over a take mixes into it.
- Monitoring: in tape mode the mic key turns the external input on and off.
- The guide has no punch-in or auto-record. **Punch-in** (the owner, 2026-12-04): while the tape plays, holding rec
  records at once, until rec is let go; the tape plays on.
  Rec held while playing round a loop records on round it (overdubbing each pass) until let go (2026-12-04).
- **The loop's end** (the owner, 2026-12-04): recording round a loop stops at its end, and the tape goes round and
  plays it. Shift + green's click ("loop overdub") keeps recording on every pass instead, the OP-1's way.
- **Count-in** (the owner, 2026-12-03: "Tape should have a count in mode"; the guide has none). A green click turns
  it on and off ("count in" on the tape's second line). With it on, record + play counts a bar: the tape stays
  still, the screen says "count 1".."count 4", and recording starts on the first frame of the bar after. The beats
  are the master clock's (its next beat, then its beats a bar), so a take lines up with the sequencers and the
  metronome; with no clock, 4 beats at `JIM_TAPE_BPM` from the press. The metronome clicks them when it runs (play
  starts it); when it doesn't, the tape clicks them itself, the metronome's sound (C6, the first an octave up).
  Stop while counting: nothing is recorded. Turned off while counting: recording at once. No pre-roll: the tape
  doesn't play the bar before.

**Other.**
- **Erase:** shift + stop, then T1–T4 (of the four shown), on the tape's page (2026-12-04; shift + tape is the
  multitracks list). It can't be undone.
- **Bars:** the master clock's beats from the tape's start, numbered in their bar above the lanes (zoomed out: the bars,
  numbered); the head's bar and beat ("3.2") under the time. The tape posts `LOCATE` with its head (ABI 7, ADR 0012)
  whenever it starts rolling or jumps, so the metronome and sequencers count the same bars.
- **Settings** (settings / tape; the module settings contract, 2026-12-04): stop inertia (off, 0.2 to 1.5 s: how long
  the reels run down; 0.75 s at start) and the loop's end (stops recording, or overdubs: shift + green's click too).
- **Zoom:** shift + orange, 1 s to 32 s of tape across the lanes (8 s at start), said big for a moment. The out
  level it replaced is gone (the owner, 2026-12-04).
- **The display (2026-12-04):** all eight lanes (the owner chose eight over four on seeing both), each take a
  rudimentary waveform from the pool's peaks (a byte a 256 samples, after the pool in bulk) in its lane's own colour;
  the four T1-T4 reach (the window) numbered white, the selected track orange (red recording), the other four grey
  with their takes dimmed; the take under the head outlined white; the record meter upright down the lanes' right,
  rising (its record level a tick across it); the loop's span a subtle green behind the lanes (dimmer while off); the ruler's bar numbers white on the bar lines, the beats between grey.
  Under the lanes one row, 14 px: on the left rewind, record, play, stop, fast forward (traditional double
  triangles, a disc, a square, all 14 px), lit when on; then the modes, each only while on, in its own place: the
  loop (green; a red dot: overdub round it), count-in (green, the beat counted beside it), bounce (an orange down
  arrow). The tricks and memos aren't shown (heard). On the right the time (scale 2), and left of it, small, the bar
  and beat over the speed; the erase's question and warnings in red in their place. The record level: a tick on the
  meter, its number beside it while turned. The loop key's and chop's marks follow the keys. The reels
  went (the owner: fun, not functional); the tape's two ends bright lines with nothing beyond them; where the last take
  ends, a dashed line. **Before:** the eight track lanes along the top of the screen and two smaller reels under them (the owner,
  2026-12-01); the lanes with their takes (grey; a track holding material shows orange; the take
  under the head blue), the playhead, and the bar markers. The loop's look isn't described: ours is a green line
  over the lanes between its points and a marker down the lanes at each; while looping is off they stay, dimmed, so
  the loop's place shows before it is switched on (the owner, 2026-12-03).
- **Length:** 6 minutes, four tracks, 44.1 kHz/16-bit. Speed changes the quality, as on tape.
- **Not specified:** encoder presses in tape mode, the tape's behaviour at stop and start (spin-down), and a general
  undo. The owner (2026-12-03): stop runs the reels down "like the weight of a vinyl deck": the speed falls evenly,
  from normal speed to rest in 0.74 s (0.37 s of tape), the pitch falling with it; stop again while it runs down
  stops at once (for putting a take under the head, 8.8). Play still starts at once.

## What it needs from the platform (the limits it finds)

| Need | Today | To build |
|---|---|---|
| **Keys:** transport, T1–T4, lift/drop/split, 1–8, mic, with shift | modules get encoders and taps only | a key event in the module ABI for the keys a module declares, delivered to the module of the current mode |
| **Modes:** the tape key shows the tape's screen and gives it the keys | only synth mode has a module | a module for each mode (synth, tape; drum and mixer later) |
| **Big memory:** about 127 MB for a full tape (8 tracks × 6 min × 16-bit mono) | modules declare L1 state only | SDRAM memory a module declares. 64 MB of SDRAM is shared, so a RAM tape is short: eight tracks take about 5.3 MB a minute each, so about a minute in 40 MB. Full length needs storage |
| **Routing:** the tape records what's heard and plays into the mix | one synth into the output | a chain: synth → tape (in: the live sound and monitored input; out: live plus tape) → master |
| **SDRAM from the audio path:** eight tracks read, one written, about 700 KB/s, from the audio interrupt | the core's uncached SDRAM traffic made the video underrun (E40, E63) | measure first. If it underruns, stage tape blocks into L1 by memory DMA, which yields to the video |
| **Tempo:** bar markers, chop, beat match | none | the core's tempo service (BPM, bar position), fixed at 120 BPM to start |
| **The display:** reels, lanes, takes, playhead | `draw` exists | the tape's own draw |
| **Keeping a tape:** across a power-off | none | the storage milestone |

## Steps (simulator first, then the unit)

| # | Step |
|---|---|
| T1 | **The platform's gaps.** Key events in the ABI, a module for each mode, declared SDRAM memory, the chain synth → tape → out, and the tempo service as a stub. |
| T2 | **Record and play.** Four mono 16-bit tracks in the tape's memory; play, stop, record (overdub); the playhead; T1–T4; record and output levels (orange). |
| T3 | **Speed and direction.** Varispeed (white, and fixed steps with shift) with interpolation; reverse; rewind and fast forward. |
| T4 | **The scrub.** Blue as a flywheel on the tape's one velocity: stopped, a turn moves the tape; playing or recording, a turn pushes it faster or slower, and the push dies away. The sound, and what is recorded, follow the velocity. Rec arm (shift + record) by hand. |
| T5 | **Loops and bars.** Green and shift + green, the loop toggle, shift + arrows; bar markers from the tempo. |
| T6 | **Takes and editing.** Lift, drop, split, join, shift + blue to slide, shift + lift, a region by the loop points. |
| T7 | **Tricks 1–8.** Loop in, loop out, loop toggle, break, reverse, chop, memo 1, memo 2. |
| T8 | **Input and erase.** The mic key's monitoring, out-to-in, shift + tape erase. |
| T9 | **The display.** Reels, lanes, takes, playhead, loop, bars. |
| T10 | **On the unit.** SDRAM streaming measured against the video (L1 staging by memory DMA if needed), the CPU cost, and the owner playing it. |

Each step gets session tests in the simulator (the tape's state recorded as UI items, and audio expectations), and
golden hashes for its sound.

## How it is built (E90)

- **A pool and segment tables.** Audio lives in a pool, the module's big memory, written only by recording, at its
  end. A track is a table of up to 32 segments: a stretch of tape and where its samples are in the pool, forwards or
  reversed. Segments with the same take number are one take. Edits change table entries, never audio: instant and
  safe in the audio path, and a dropped copy doesn't change when the original is recorded over.
- **Overdub** writes the old audio plus the input into new pool space, put over the old segments. The pool is never
  reclaimed (no compaction yet): when it is full, recording stops and the screen says "tape full".
- **A take's edges** (E191): the input fades in over a recording's first 2.9 ms and out over its last, so a
  sound already playing when recording starts or stops doesn't pop; not at a loop pass or a turn, where it goes on.
- **Our choices where the guide is silent:**
  - Tricks on 1–8: 1 loop in, 2 loop out, 3 loop on and off (shift: loop the take under the head), 4 break,
    5 reverse, 6 chop, 7 and 8 memos (shift stores; held recalls; both held, halfway).
  - Break, reverse and chop play from a second head, which gives the sound back to the tape on release, in time.
  - Loop points sit on bar lines (the owner, 2026-12-04): loop in and out take the nearest, green moves one a bar a
    detent, a loop is a bar at least; the bar's number flashes green as a point lands on it.
  - Lift takes the loop's region only while the loop is on; otherwise the take under the head.
  - Shift + lift: all eight tracks (the owner, 2026-12-04), which holding shift lights; drop puts each back on its own.
  - The take "under the head" includes one the head has just stopped after (or before, recorded backwards).
  - An orange click: bounce (out to in), the tape's own sound recorded too.
  - The mic key (the core's): the external input on or off, shown in the bar; shift + mic: the inputs list (mic, line
    in, the library), the one chosen the input for everything.
  - Erase: shift + stop, then T1–T4 of the four shown.
  - Rewind and fast forward: eight times, while held.
  - Shift + white: speed in seven steps, -12, -7, -5, 0, +5, +7, +12 semitones (were the ratios 1/2 to 2).
- **Its tracks out (m5-mix.md; since E285 through the tracks service, in `process`, where this says
  `process_tracks`):** `process_tracks` gives each of the 8 tracks on its own, as
  its 16-bit sample times the tape's gain (Q12), shifted up by 4, so the mixer's sum at unity is
  `process`'s bit for bit. The tape still records the live sound it's given, but in that mode it no
  longer passes it on.
- **Not yet:** the mixer's parameters in the memos (no mixer yet), FM
  radio and USB audio as inputs, keeping a tape over a power-off (the storage milestone), the pool's compaction.

## To do: the six-minute tape, kept on the storage (the owner, 2026-12-09)

Today the tape is all in RAM: eight mono 16-bit tracks, about 705 KB a second, so about 39 s in the 27 MB it has
(E255), and gone at power-off. The owner: "39 seconds is really short. I kinda want a full six-minute tape."

Decided:
- **Eight mono tracks stay.** Stereo is two tracks linked and panned hard left and right, by a UX still to design
  ("we'll probably come up with some UX to record in stereo to link two tracks together"); no stereo track format.
- **Six minutes**, as the guide says (254 MB for a full tape: about half the storage).

The shape (not designed in detail; the stock firmware does the same in outline: raw chunks on the NAND and a table
of them, docs/research):
- the tape's audio in chunks on the storage (ADR 0011), only the chunks that hold sound; a table of chunks and the
  takes, loop and head kept with it, so a tape survives a power-off;
- the RAM the tape has now becomes a window round the head (about 39 s), filled ahead and written behind by the main
  loop; the audio path never waits for the flash;
- to settle first, on the unit: sustained page reads and writes while audio and the screen run (the manual predicts
  about 7 MB/s read, E137; never measured under load), the store's housekeeping pauses, and the wear of recording;
- the hard cases: a jump beyond the window (a far loop point, a memo: keep loop regions loaded, or a short gap),
  reverse and fast wind streaming the other way, disk mode while a tape is open;
- it comes with the `tracks` service (ADR 0020): the core lends the tape its window.

Order: after the `tracks` and `album` services, before `midi` unless the owner says otherwise.
