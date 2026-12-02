# The tape module (M4.7, first)

**Status:** a plan, 2026-12-01. The owner's direction: the first tape recreates the original OP-1's tape, every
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
- **Shift + blue:** slides the selected take along the tape, stopping where it would touch another take.
- **Green:** the loop's end. **Shift + green:** the loop's start.
- **White:** tape speed (varispeed), even while recording. **Shift + white:** speed in fixed steps.
- **Orange:** the record level, which is also the synth's and drum's level into the tape. **Shift + orange:** the tape
  output's level, in finer steps.
- **Encoder presses:** the guide gives none.

**Transport.**
- **Record + play:** recording starts on the selected track.
- **Shift + record:** rec arm. The reels stop and blue moves the tape by hand, so the pitch follows the turning speed.
- **Play:** play. **Shift + play:** reverse.
- **Stop:** stop. **Stop + left:** to the start. **Stop + right:** to the end of the last take.
- **Left and right:** rewind and fast forward.
- **Shift + left and right:** one bar back or forward when stopped; while looping, they move the loop.

**Tracks: eight** (the owner, 2026-12-01; the original has four). T1–T4 select tracks 1–4 to record or edit, and
shift + T1–T4 tracks 5–8. Each track is mono. The track count is a single constant.

**Editing.** Takes are the unit: what one recording left.
- **Lift:** the take under the head goes to memory. It is also delete. **Shift + lift:** all four tracks.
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
- The guide has no punch-in or auto-record.

**Other.**
- **Erase:** shift + tape, then T1–T4. It can't be undone.
- **Bars:** with beat match on (the core's tempo), bar markers show above the tracks, 16 steps a bar.
- **The display:** the eight track lanes along the top of the screen and two smaller reels under them (the owner,
  2026-12-01); the lanes with their takes (grey; a track holding material shows orange; the take
  under the head blue), the playhead, and the bar markers. The loop's look isn't described.
- **Length:** 6 minutes, four tracks, 44.1 kHz/16-bit. Speed changes the quality, as on tape.
- **Not specified:** encoder presses in tape mode, the tape's behaviour at stop and start (spin-down), and a general
  undo.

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
