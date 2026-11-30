# M4: The module platform

**Status:** sketch, 2026-11-30. It becomes a plan once M3's keys and sound
work. API design can start on the host before then.

## Goal

The goal is one very simple module of each type, written only against public
headers, together with the primitives other developers will reuse. The simple
modules aren't the point. They prove the API, and they are the examples a new
developer copies.

| Type | First module | Proves |
|---|---|---|
| Synth, melodic | `sub` (exists), with a UI | the engine ABI with parameters, a UI and help |
| Synth, rhythmic | a minimal drum voice per key | the per-key sound model |
| Effect | a simple delay or drive | one ABI for a synth's slot and the master rack |
| Timeline | a 4-track tape in RAM, no storage | transport, tracks and the playhead |
| Recorder | the master recorded to RAM, played back | the end of the chain, with no storage yet |
| Input | the mic, with level and monitoring | the codec ADC path |
| Sequencer | a plain endless-style step recorder | note generation, tempo and sync |

## What every module gets from the core

- **Its contract.** A descriptor with a type, ABI version, name, and state
  size and alignment. The host owns memory and time, as the engine ABI does
  today.
- **Four encoders.** These are the OP-1's constant, and the same rule as
  today's four parameters.
- **Help.** Each module declares what every control does. Holding the help
  key shows it, drawn by the core so it looks the same everywhere.
- **Drawing.** A canvas clipped to the module's area, text in one or two
  fonts (`screen_text.c` is the start), lines, fills, coverage-mask icons,
  and standard widgets: dial, value readout, meter, waveform.
- **UI conventions,** written down once and followed everywhere: the
  encoder colours, where the parameter names go, what shift does, and how a
  module shows that it's selected.
- **Services.** Tempo, the metronome, the transport, the battery and volume.
  Modules read these and never own them.

## Open design questions

- **How modules get onto a unit.** They could be compiled into the image,
  which is simple, safe and needs one reinstall per change. Or they could be
  loaded at runtime from storage, which is how a platform grows but needs
  storage, relocation and a sandbox story. A decision is needed, recorded as
  an ADR. A likely path is compiled-in first, with the ABI kept loadable.
- **Real-time safety.** Audio callbacks must never block or allocate. That
  can be enforced by review and tests, or by the loader's checks.
- **Effects on a synth.** How many slots, and whether order is fixed or user
  chosen.
- **Timeline and recorder memory.** RAM only until storage exists. 64 MB of
  SDRAM, shared with everything else, holds at most about 3 minutes of four
  mono 16-bit tracks (about 1 minute of four stereo 24-bit tracks). A
  stock-length tape needs storage.
