# Signal flow: how audio, notes and time move through JimOS

**Status:** the owner's direction, 2026-12-02. It shapes the slot chain (M4.2,
M4.3) and the ABI freeze ([m4-modules.md](m4-modules.md)). Where this and
m4-modules.md differ, this is newer.

```
                     ┌──────────────────── CLOCK slot ────────────────────┐
                     │ tempo, meter (3/4, 7/8, loose), the click           │
                     │ ours first; external sync later (Ableton Link, MIDI)│
                     └────────┬──────────────────┬──────────────┬──────────┘
                              │ ticks            │ sync         │ bars
 keys / MIDI in               ▼                  ▼              ▼
      │                (note effects)     (modulators)   (the tape's bar marks)
      │ to the instrument chosen last
   ┌──┼───────────────────────────────────────────────────────────┐
   │  ▼     CHANNELS: one synth, one drum, the input (OP-1 style) │
   │  NOTE EFFECTS (0..n) ──► SOURCE ──► INSERT EFFECTS (0..n) ─┐ │ ◄──────┐
   │  arp, chord, key lock,   • synth (melodic)     ▲           │ │        │
   │  sequencer, auto-chord   • drum                │           │ │  master
   │                          • sampler (later) ◄── input,      │ │  modulators
   │                            out-to-in, tape     │           │ │  reach any
   │                          • input (mic, line;   │ moved by  │ │  channel
   │                            USB, FM later)      │           │ │        │
   │  MODULATORS (0..n): the channel's own, used first           │ │        │
   └─────────────────────────────────────────────────────────────┼─┘        │
                                                                 ▼          │
                                   ┌──────────────────────────────────┐     │
                                   │ MULTITRACK slot (the tape)       │     │
                                   └──────────────┬───────────────────┘     │
                            tape tracks + live channels                     │
                                                  ▼                         │
                                   ┌──────────────────────────────────┐     │
                                   │ MIXER slot: each track's level   │     │
                                   │ and pan, into one stereo signal  │     │
                                   └──────────────┬───────────────────┘     │
                                                  ▼                         │
                                   ┌──────────────────────────────────┐     │
                                   │ MASTER BUS                       │     │
                                   │  MASTER (0..1): first, if it has │     │
                                   │  a process(); else a page only   │     │
                                   │  EFFECTS (0..n): EQ, drive, …    │     │
                                   │  MODULATORS (0..n): its own, and │     │
                                   │  the global pool ────────────────┼─────┘
                                   └──────────────┬───────────────────┘
                                                  ├──► OUT-TO-IN: back as an
                                                  ▼    input (resample, bounce)
                                   ┌──────────────────────────────────┐
                                   │ RECORDER slot: the final capture │
                                   └──────────────┬───────────────────┘
                                                  ▼
                                   + the click (after the recorder: never
                                                  │  recorded, E333)
                                                  ▼
                                       headphones / line out / USB

  UTILITY slots: settings pages (safe-area finder, tuner, meters, the sound
  path, MIDI and USB settings…), off the audio path or reading it only
```

## Slot kinds

| Kind | Takes | Gives | Examples |
|---|---|---|---|
| Clock | an external source, optionally | ticks, tempo, meter, a click | ours; Ableton Link, MIDI clock (others' packages) |
| Note effect | notes | notes | arpeggiator, chord, scale/key lock, sequencer, auto-chord (per instrument) |
| Source | notes (a sampler: audio too) | audio | synth, drum, sampler, input (mic, line, out-to-in; USB, FM later) |
| Modulation | the clock, optionally | parameter changes | LFO, envelope, envelope follower |
| Insert effect | audio | audio | drive, EQ (E94, E96, E97) |
| Multitrack | channels | tracks (as many as it declares) | ours: the tape, 8 tracks (tape.md); others: a 2-track overdubber, a looper, a tracker |
| Mixer | the multitrack's tracks, however many, and the live channels | stereo | ours: each track's level and pan; others: sends, per-track effects |
| Master effect | audio | audio | the same modules as inserts |
| Master | the mixer's sound, before the master's effects, if it has a `process()` | the master, or nothing (a page only) | none ships (ADR 0020 section 3, E300, E332); to start one: `jimos module new NAME --kind master` |
| Recorder | the master | a recording | album |
| Utility | — | a settings page | safe-area finder (E42) |

An effect module is written once and works as an insert or on the master.

## Decisions (the owner, 2026-12-02)

- **Channels: OP-1 style.**
  - One synth, one drum and the input play live together.
  - The keyboard plays the instrument chosen last (E98 already does this for
    synth and drum).
  - More parts come from the tape. This keeps the CPU budget predictable.
- **Effects: unlimited within CPU.**
  - A channel's insert chain, and the master's, may be any length.
  - The limit is the audio budget, read from the per-module CPU meters
    (M4.4): the OS refuses an effect that wouldn't fit, and says so.
- **Modulation: per channel, any number** (the owner, clarified the same day).
  - Each channel (synth, drum, input) has its own modulators, as many as it
    likes within CPU, like its effects: LFOs, envelopes, followers.
  - A channel's modulators are part of its sound, and aim at parameters of
    its source or its effects.
- **The master's modulators are the global pool** (the owner, the same day).
  - The master has any number of modulators, like a channel, aimed at its
    own effects.
  - They are also shared: any channel's parameter can follow a master
    modulator. A channel's own modulators come first; the master's are the
    ones everybody can reach.
  - Because modulation is aimed by slot and parameter, this needs nothing
    beyond a master modulator aiming outside the master.
  - **To settle when built:** a channel's sound that refers to a master
    modulator absent from the current project (the sound loaded elsewhere).
    Proposed: the link is kept but inactive, and the screen shows it as
    missing.
- **The clock slot** (not "metronome": the owner's name).
  - It provides tempo, meter (odd and loose meters included) and the click,
    and replaces the tape's fixed 120 BPM.
  - It's a slot so that others can replace it: for example, a full Ableton
    Link package for JimOS, or MIDI clock sync. Keep its interface open
    enough for that.
  - **The click never reaches the recorder** (the owner, 2026-12-10,
    replacing "headphones only, or into the master (recorded)"): it joins
    after the recorder (E333), or, once the clock has the setting, goes to
    the headphones only; never on a path the album records. Today it goes
    to every output, after the recorder.
- **Note effects** are their own kind ("performance" or "MIDI" effects),
  a chain per instrument before its source, as the OP-1's sequencers are:
  - arpeggiator;
  - chord;
  - key binding: everything collapses into a key or scale;
  - auto-chord;
  - sequencers.

- **No fixed number of tracks** (the owner, 2026-12-02). The multitrack is a
  slot, and its module declares how many tracks it has: 8 for our tape, but
  2 for an overdubber, 1 for a looper, or a tracker with its own idea of
  tracks. The mixer adapts to the count it's given, and nothing in the host
  assumes 8. The same goes for the rest of the graph: no count is built in
  that a module could declare instead.

## Noted for later

- **A sampler** is a source that takes audio: from the input live, or from
  the tape or the master. Build one eventually. The source slot's interface
  has to allow an audio input for it.
- **Per-track effects on the multitrack:** keep the door open, but don't
  plan it now. The mixer slot is where they would go: a replacement mixer
  with per-track effects or sends.
- **USB and FM as inputs** (tape.md's "not yet").

## What this means for the next steps

1. **The slot chain (Core/ABI):**
   - the channels (source, inserts, out);
   - the mixer slot (levels and pan);
   - the master bus and its effects;
   - the recorder stage, even if only a pass-through at first.

   Drive and EQ become playable as inserts and on the master.
2. **The clock slot and the tempo service:** the tape's bars and the
   sequencers follow it.
3. **Note-effect and modulation kinds** in the ABI (modulators per channel
   and on the master, any number, aimed by slot and parameter; the master's
   reachable from every channel), then **the ABI freeze**.
4. **Per-module CPU meters (Platform, M4.4)** go with step 1, because
   "unlimited within CPU" needs them to say no.

## Compared with the original OP-1 (its guide, v2.2, read 2026-12-02)

Sections cited are the guide's, at `teenage.engineering/guides/op-1/original`.

**What matches.**
- **Effects:** one effect per sound, synth and drum (T3, 5.5 and 6.1), saved
  with the sound (5.2, 5.7). Master effects are "the same effects… modified
  for stereo" (9.5). JimOS: any number.
- **LFO:** one per sound (T4), able to "modulate any synthesizer engine,
  envelope or effect parameter" (5.6, 15.1). Its modes include sources such
  as the mic, line, radio, g-force and MIDI CC (15.2). JimOS: any number per
  channel, plus the master's as a global pool, which the OP-1 doesn't have.
- **Sequencers:** "both Synthesizer and Drum mode have their own dedicated
  sequencer memory" (7.1). They hold notes, not audio.
- **Tempo:** "the master tempo for all sequencers, tempo-synced LFOs and
  tape" (10.1), with free, beat-match (MIDI sync out), sync (MIDI clock in)
  and PO sync modes. That's the clock slot, and why it is replaceable.
- **Album:** "records directly from master out" (13.1). That's the recorder
  stage.
- **Inputs:** line, mic, FM radio, USB audio, and out-to-in, i.e. resample
  (12.1, 8.11). They feed sampling in synth and drum mode (12.2-12.5), and
  monitoring and recording on tape (12.3, 12.7).

**Taken from it (2026-12-02).**
1. **A mixer stage** between the multitrack and the master, *adopted as a
   mixer slot (the owner): ours by default, replaceable*. "The mixer
   transforms the four tape tracks into one stereo signal" (9.3): each
   track's level and pan, then the master's EQ (9.4), effect (9.5) and drive
   (9.6). In JimOS the master's chain is any number of effects, so EQ and
   drive are effects like any other.
2. **Note effects per instrument,** before its source, as the OP-1's
   sequencers are, rather than one chain for the whole device. *Adopted.*
3. **Out-to-in:** the master's output as an input, a source for the sampler
   and the tape (resampling, bouncing). *Adopted.*
4. **A sound-path page.** The OP-1 has a Sound Path screen in mixer mode
   (shift + mixer, 9.2), "from the moment you hit a key… until it reaches the
   speaker or line out". A warning symbol lights when "any critical level is
   set to zero". JimOS's chains are longer, so a page showing them, and
   flagging a muted or zeroed stage, is worth having. The guide doesn't show
   the screen; op1emu running the stock firmware can (research only,
   SAFETY.md S6).
