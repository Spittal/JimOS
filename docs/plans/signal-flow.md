# Signal flow: how audio, notes and time move through JimOS

**Status:** the owner's direction, 2026-12-02. It shapes the slot chain (M4.2,
M4.3) and the ABI freeze ([m4-modules.md](m4-modules.md)). Where this and
m4-modules.md differ, this is newer.

```
                     ┌──────────────────── CLOCK slot ────────────────────┐
                     │ tempo, meter (3/4, 7/8, loose), the click           │
                     │ ours first; external sync later (Ableton Link, MIDI)│
                     └───┬───────────────┬───────────────┬─────────────────┘
                         │ ticks         │ sync          │ bars
 keys / MIDI in          ▼               ▼               ▼
      │          ┌────────────────┐  (modulation)   (the tape's bar marks)
      └─────────►│ NOTE EFFECTS   │  arp, chord, scale/key lock,
                 │ chain (0..n)   │  sequencer, auto-chord
                 └───────┬────────┘
                         │ notes
   ┌─────────────────────┼──────────────────────────────────────┐
   │ CHANNELS: one synth, one drum, the input (OP-1 style)      │
   │                     ▼                                      │
   │  SOURCE slot ──► INSERT EFFECTS (0..n) ──► channel out ──┐ │ ◄──────┐
   │   • synth (melodic)        ▲                             │ │        │
   │   • drum                   │ parameters moved by         │ │        │
   │   • sampler (later)        │                             │ │  master
   │     ◄── audio from the input (or the tape)               │ │  modulators
   │   • input (mic / line; USB and FM later)                 │ │  reach any
   │                            │                             │ │  channel
   │  MODULATORS (0..n): the channel's own, used first        │ │        │
   └──────────────────────────────────────────────────────────┼─┘        │
                                                              ▼          │
                                   ┌──────────────────────────────────┐  │
                                   │ MULTITRACK (the tape): 8 tracks  │  │
                                   └──────────────┬───────────────────┘  │
                              tape out + live channels                   │
                                                  ▼                      │
                                   ┌──────────────────────────────────┐  │
                                   │ MASTER BUS                       │  │
                                   │  EFFECTS (0..n)                  │  │
                                   │  MODULATORS (0..n): its own, and │  │
                                   │  the global pool ────────────────┼──┘
                                   └──────────────┬───────────────────┘
                                                  ▼
                                   ┌──────────────────────────────────┐
                                   │ RECORDER slot: the final capture │
                                   └──────────────┬───────────────────┘
                                                  ▼
                                       headphones / line out / USB

  UTILITY slots: settings pages (safe-area finder, tuner, meters, MIDI and
  USB settings…), off the audio path or reading it only
```

## Slot kinds

| Kind | Takes | Gives | Examples |
|---|---|---|---|
| Clock | an external source, optionally | ticks, tempo, meter, a click | ours; Ableton Link, MIDI clock (others' packages) |
| Note effect | notes | notes | arpeggiator, chord, scale/key lock, sequencer, auto-chord |
| Source | notes (a sampler: audio too) | audio | synth, drum, sampler, input |
| Modulation | the clock, optionally | parameter changes | LFO, envelope, envelope follower |
| Insert effect | audio | audio | drive, EQ (E94, E96, E97) |
| Multitrack | channels | audio | the tape (tape.md) |
| Master effect | audio | audio | the same modules as inserts |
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
  - **The click's destination is a setting:** headphones only, or into the
    master (recorded).
- **Note effects** are their own kind ("performance" or "MIDI" effects):
  - arpeggiator;
  - chord;
  - key binding: everything collapses into a key or scale;
  - auto-chord;
  - sequencers.

## Noted for later

- **A sampler** is a source that takes audio: from the input live, or from
  the tape or the master. Build one eventually. The source slot's interface
  has to allow an audio input for it.
- **Per-track effects on the multitrack:** keep the door open (the tape's
  mix shouldn't assume dry tracks forever), but don't plan it now.
- **USB and FM as inputs** (tape.md's "not yet").

## What this means for the next steps

1. **The slot chain (Core/ABI):**
   - the channels (source, inserts, out);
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
