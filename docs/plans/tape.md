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

**Stereo by pairs** (E353; the owner, 2026-12-10). Neighbouring tracks link as a stereo pair: 1-2, 3-4, 5-6, 7-8.
- **The gesture:** hold a track key and press its neighbour's (T1 and T2, or T3 and T4; with shift, 5-6 and 7-8): the
  two are linked, and the same again unlinks them. The track first held stays chosen. A pop-up says "tracks 1-2:
  stereo" (or "mono"). The guide has no stereo tracks; chords of two keys are its way elsewhere (rec + play, stop +
  left), and the two keys of a pair are the two tracks.
- **Recording** onto either track of a linked pair records the live sound's left into the odd track and its right
  into the even one (a mono track records the sum, as before); with a bounce each side hears the tape's own side.
- **The edits** act on both: lift and drop (a pair's clip drops back onto the chosen track's pair; a mono take
  dropped onto a pair goes on both), split, join, slide (both as far as both can go), erase. Loop the take uses the
  chosen track's.
- **The screen:** a bracket joins the pair's numbers, both numbers orange (red recording) while it is the pair chosen,
  and the recording drawn on both lanes.
- **The sound:** alone, the tape plays a pair hard left and right; it tells the core (the tracks service's
  `stereo`), so the mixer does the same.
- **The pool:** a pair's recording is its two sides interleaved, left on even samples and right on odd, one append
  point as always; each track's segment reads every other sample (`seg.wide`, the byte that was padding: every table
  written before reads as it did). The window, the chunks and the storage are unchanged. A take's peaks are the two
  sides', so both lanes draw the louder.
- **Kept:** the links are in the tape's settings (version 2; version 1 loads with none).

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
- **Eight mono tracks stay.** Stereo is two tracks linked and panned hard left and right ("we'll probably come up
  with some UX to record in stereo to link two tracks together"); no stereo track format. Built in E353 (above,
  "Stereo by pairs").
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

## The six-minute tape: the design (2026-12-09; measured first, E301)

**What was measured** (the unit, the tape's page animating, the tape rolling, a note held; E301): the store reads
8 KB in 1.4 ms (1.8 at worst), so a piece every main-loop pass is 1.1 to 1.8 MB/s and 32 KB a pass 3 MB/s; it
writes 240 to 420 KB/s (a page a pass); a 128 KB file's write call holds the loop 5.7 ms; the store's collection
never held it longer than a plain write does; audio late 0, the screen 38 to 42 frames a second; 445 MB free.
The tape needs 705 KB/s read with eight full tracks (1.41 MB/s at +12 semitones) and 88 KB/s written (176).

### What stays, and what changes

The tape stays what E90 made it: **a pool** of mono 16-bit audio written only at its end, and per track **a table
of segments** pointing into it. Every edit (lift, drop, split, join, slide, erase) is a change to table entries;
overdub writes old plus new into new pool space. None of that changes, so none of it copies audio on the storage
either.

What changes is where the pool lives. It becomes a long row of **chunks**, each 65,536 samples (1.49 s of a track)
and 256 bytes of its waveform's peaks, numbered from 0 as the pool grows. Chunks are **files on the storage**; the
tape's big memory (24 MB on the unit) is no longer the pool but **slots**, each holding one chunk: the chunks near
the head, the one being recorded, a loop's. A pool sample is chunk `index >> 16`, and it is in RAM if that chunk is
in a slot.

Only what was recorded exists: a tape with one minute on two tracks is 81 chunks, 10.6 MB.

### On the storage (ADR 0011: files, written whole)

```
tape/table            the table: one file, written whole (the store's atomic write: the old one or the new)
tape/00/0000 ...      chunk 0x0000: 256 bytes of peaks, then up to 131,072 bytes of samples (little-endian)
tape/00/00ff
tape/01/0100 ...      256 chunks a folder (the store lists 1,024 names a folder)
```

- **A chunk file** is written whole when its chunk is full, and once more if a recording ended inside it and a
  later one filled it. The samples a file holds never change afterwards: the pool is only appended to.
- **The table** is the tape's own (the core doesn't read it): a magic word, a version, a length and a checksum; the
  head, the pool's end, the next take's number; each track's segments; the clipboard; and, while a recording is
  open, where it started and how far it has got. About 5 KB. The loop, the speed and the levels stay in the setup
  with the tape's other settings, as today.
- **The order is the safety.** The store's queue is first in, first out (`yaffs_fs.c`, `queue_step`), and each file
  is old or new, never half. The tape asks: the chunks, then the table that points at them, then the removal of
  chunks the table no longer uses. So whatever the power does:
  - before a chunk landed: the old table, which never mentions it;
  - after the chunks, before the table: the old table; the new chunks are strays, removed after the next table;
  - after the table, before the removals: the new table; the dead chunks are strays, removed after the next table.

  A table never points at a chunk that isn't there, and no chunk a table points at is ever removed.
- **What a power cut loses:** while recording, the table follows the recording a chunk behind: it is written each
  time a chunk is, saying how far the open recording has got. At a cut the tape that loads has the recording up to
  the last table: at most the chunk being filled and the one in the queue, about two seconds (1.5 s of audio and
  the half second it takes to land). Stopped, an edit is on the storage within a second.
- **Strays** (chunks no table uses) are removed by the core after each table is written, from the list of chunks
  in use the tape gives with it; at start the first table written sweeps what a cut left.
- **Wear:** 41 blocks a recorded minute, spread over the free blocks: no constraint (E301).

### The service (ADR 0020: the tracks service's window)

The module never touches the store. The `tracks` service gains a state and four requests, all about "the song":
numbered chunks and one table, in a folder that is the core's (`tape/`).

- **State** (`jim_tracks_song`, read only): `ready` (the storage is mounted and the song's folder read; 0 while it
  mounts, and for ever where there is no storage: the memory is then all the tape there is, as before);
  `table_bytes` (the table's size, 0: no tape yet); `asked` and `done`, counting requests taken and carried out, in
  order; the last eight results; `chunk_max`, the largest chunk file; `room`, the chunks the storage can still take.
- **Requests**, each naming a place in the module's own big memory by its offset (so there is no pointer to check,
  isolated or not: the core checks offset + length against the memory it lent):
  - `fetch(chunk, at, bytes, urgent)`: that chunk's first bytes into memory (zeros where the storage has none);
  - `keep(chunk, at, bytes)`: memory to the storage as that chunk, replacing it;
  - `commit(at, bytes, used_at, used_bytes)`: the table, then every stored chunk whose bit isn't set in the
    `used` bitmap removed;
  - `table(at, max)`: the table read back.

  A request is taken (a place in a queue of 16) or refused (the queue is full: ask again next pass); the core
  carries them out in order from the main loop, a bounded step a pass: a fetch reads 8 KB a pass (32 KB if
  `urgent`: 5 ms, E301), a keep is one write call (5.7 ms), a commit one small write then a few removals a pass.
  The module asks from `background()` (every main-loop pass), two a pass isolated.
- **Isolation:** the window is the role's memory, already lent (E286). The core writes fetched audio into it and
  reads kept audio from it; the module reaches nothing else. `storage` is not needed and not declared.
- **The core's part** (`core/os/src/song.c`): the queue, the folder's paths, which chunks are stored (a bit each,
  read from the folder at start and after disk mode), and its own count of the storage's changes, so that a chunk
  file made every 1.5 s doesn't restart the sample library's walk and the module scan (E301: 20 to 32 ms a file).

### The window (the tape's side)

The big memory: a few tables (which slot holds which chunk, which chunks exist, their peaks for the lanes: 0.6 MB)
and **178 slots** on the unit (24 MB). With all eight tracks full that is 22 chunks a track: **33 s of tape round
the head**; with two tracks it is over two minutes.

- **The audio path reads RAM only, by the same instructions as today.** A track's cursor (what it holds over a
  stretch of tape: a segment's samples, or silence) is cut at chunk edges and points into the slot; a chunk that
  isn't in a slot is a cursor that says "silent, and missing". The per-sample read is unchanged: no table lookup, no
  branch added. A cursor is looked up again at each chunk edge (every 1.49 s a track) and when the window changes.
  The read of the next sample for interpolation gets a cursor of its own, so a head resting on a chunk's edge
  doesn't look up twice a frame.
- **Fill-ahead**, by `background()`, every pass, in this order of need:
  1. the chunk being recorded into and the next two (slots only: nothing to read);
  2. the selected track's audio from the head 3 s on in the tape's direction (an overdub reads it);
  3. every track's from the head 3 s on, and 1 s back;
  4. while a loop is on, every track's over the loop, if it fits in half the slots;
  5. every track's further on (to 20 s) and back (to 8 s), nearest first.

  A wanted chunk not in a slot takes the slot of the least wanted chunk that isn't waiting to be written. The
  distance ahead scales with the tape's speed. "Urgent" is anything within 2 s of the head.
- **Write-behind.** Recording writes into the slot of the pool's last chunk. When a chunk is full (and past the
  128 samples a recording's end may still fade), `background()` asks `keep`, then `commit`. A slot is free for
  another chunk once its `keep` is carried out (the store has copied it). So the write-behind's queue **is the
  window**: every slot not yet kept. At normal speed that is one or two slots; if the store stalls, up to all 178
  (23 MB: four and a half minutes of recording) before anything gives.
- **Never late audio, never lost audio. At an edge:**
  - *Playing* into a chunk that hasn't come: that track is silent until it does; the tape keeps time (the head, the
    clock and the other tracks go on). Nothing waits.
  - *Recording* with no slot for the next chunk (every slot waiting to be written: the store has stalled for
    minutes, or failed): the recording ends there, as at "tape full", and the screen says "storage slow". What was
    recorded is kept.
  - *Overdubbing* where the track's old audio hasn't come (it is asked for first, so this takes a store that isn't
    answering): the recording ends there too. It never records over audio it couldn't read: that would lose it.
  - *The storage full or failing* (a `keep` refused): the recording ends, "storage full"; the chunks not kept stay
    in their slots and are asked again; nothing in a slot is given up while it isn't kept.
- **Jumps.** Within the window (a bar back or on, a short loop, the tricks' second head: all within seconds of the
  head) nothing is heard. A loop that fits half the slots stays loaded whole, so going round it is seamless: with
  eight full tracks that is 16 s of loop, with four 33 s. A longer loop, stop + left or right, a drop far along:
  the tracks come in as their chunks do, the nearest first: eight chunks, 1 MB, about half a second at 32 KB a
  pass (E301: 3 MB/s). To be measured in stage 3.
- **Reverse** is the same window the other way: "ahead" is the tape's direction.
- **Varispeed** to +12 semitones needs 1.41 MB/s for eight full tracks: inside what 8 to 32 KB a pass gives.
- **Fast wind (8 times) and a hard scrub (12 times)** need 5.6 to 8.5 MB/s: more than the store reads. The window's
  33 s last four seconds of winding; past it the wind is silent, and the sound is back half a second after it
  stops. (A wind heard all the way would need a small copy of the tape at a lower rate: not now.)
- **Start:** the table is read once the storage is mounted (0.3 s, E301, plus the summaries of a full tape's
  blocks); until then the tape shows "loading" and doesn't record. Then the chunks at the head. The lanes'
  waveforms come from each chunk's peaks, read 256 bytes a chunk a pass: a full tape's in about 10 s.

### Editing

Lift, drop, split, join, slide and erase change segments, as now, and then the table is written. A chunk no
segment and no clipboard entry uses is dead: it goes with the next table's removals. Erasing a track is a table
write and its chunks' removal: no audio is read or written. The clipboard is in the table, so a lifted take
survives a power-off.

The pool's numbering only grows: 2^31 samples, 13.5 hours of recording on one tape, however much was erased since.
At its end the tape says "tape full". Numbering the chunks again from 0 (renames, no audio copied) is not built.
The tape is full, too, at 2,048 chunks in use (the lanes' peaks table): a full six minutes on eight tracks is
1,938.

### Disk mode, the album, the simulator

- **Disk mode** shows the storage's files, so the owner sees a `tape` folder of numbered chunk files and `table`.
  They can be copied off and back as a backup of the tape. They aren't audio files a computer opens (a 256-byte
  head, raw 16-bit mono, a take's audio in pool order, not tape order): exporting tracks as audio files is a later
  step. Disk mode doesn't start while the tape has chunks waiting to be written (as it doesn't while the album
  records); while it is on, the store refuses writes, so the tape plays what it has loaded and doesn't record.
  When it ends the core reads the folder again.
- **The album and the tape at once.** The platform's one stream is the album's; the tape doesn't use it (its chunks
  are whole files through the queue), so both can be written together. They share the queue's page a pass:
  176 KB/s of album and 88 KB/s of tape is more than the 240 KB/s the store gives at worst with the screen running
  (E301). The album's ring (24 s) and the tape's slots take the difference for a while; a long recording of both at
  once will end one of them with "storage slow". A second page a pass when the queue is long would lift it (a
  change to the main loop's budget in ADR 0011, not to the NAND driver): for the owner.
- **The simulator** runs the same code: its store is a directory. `jimos sim` gains `store slow MS` (each storage
  call answers "not yet" for that long), `store fail` (writes refused) and `tape reload` (the tape module's state
  and memory given up and loaded again from the storage, as a restart does). The core's `song.c` is tested on the
  host over a pretend store that can be slow, fail, fill, and cut the power between any two writes.

### Without a storage

Where there is no storage (a test calling the module alone, `jimos-os-nostore`), the window is the whole tape, as
today: every chunk has its slot for good, the tape is as long as the memory, and nothing is kept. One code path:
the short tape is the long tape with every chunk loaded.

### As built (E302, E303, E306-E308): where it differs from the above

- The state says `room_kb` (the storage's free space in KB), not a count of chunks.
- A fetch's `urgent` makes its reads larger (32 KB a pass); it doesn't jump the queue: the store answers in
  order, and the tape asks one thing a pass, the nearest chunk first, so the queue is short.
- The lanes' peaks are only those of the chunks in the window: a take whose chunks aren't in the memory is drawn
  as a thin band. Reading every chunk's peaks at the start is not built.
- The chunk numbers go to 32,768 (the pool's numbering), with a bitmap of those in use; the limit of 2,048 chunks
  in use is not there: the storage's room is the limit ("storage full").
- The simulator: `store slow MS`, `store fail`, `store well`; a restart is `module load` of the tape's
  module file (a new state and memory).
- A chunk's write is handed to the store a part a pass (E306: `jim_hal_store_write_begin`/`_part`, the unit's 8 KB,
  half a millisecond), not in one 9 ms call; the store writes none of it until it has all of it, so the chip sees
  what one call left. The simulator's store takes it whole.
- The storage's numbers (`jim_hal_storage_info`, asked several times a pass) keep their count of dead pages until
  the filesystem's index changes (E308: 0.56 ms a call before).
- A stopped tape's page settles: its meter is 0 below the scale's floor (E307).

