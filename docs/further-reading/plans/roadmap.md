# Roadmap

**Status:** living document, started 2026-11-30 from the owner's direction.
Each milestone has its own plan file; this page says how they fit together.
Tick items in the milestone files, not here.

## What JimOS is for

JimOS is meant to be the firmware hackers use to keep their OP-1s alive and
extend them. It is a **platform** first. The core (audio, display, keys,
power, storage, USB) belongs to JimOS. Almost everything a musician touches is
a **module** built on the core's public API. The built-in modules use the
same API as everyone else's.

It should feel different from TE's firmware, but familiar. The OP-1's
hardware keys stay; we take their workflow cues from the stock firmware.

**Developer experience is a goal of its own.** A platform lives or dies by how
quickly someone can try an idea. So JimOS aims for:

- tight loops: build, send over USB and run in seconds, with no reinstall;
- modules that reload while the OS plays;
- logs, crash reports, meters and screenshots over USB;
- a simulator of the whole OS, where about 99% of the work can be done and
  tested with no hardware.

Almost all JimOS development is expected to be done with AI coding agents.
So every tool is built for an agent to run, read and act on:

- headless and deterministic;
- text and JSON beside the pixels;
- golden screenshots and audio hashes;
- an MCP server.

See [developer-experience.md](developer-experience.md). These ship with the
hardware work (M3), not after it.

## Module types

One mode key per type, where the hardware has one. Every type is a plugin
behind a small, versioned C ABI: the module ABI
(`core/engine/include/jim/module.h`, ADR 0007).

| Type | Key | What it is | Examples |
|---|---|---|---|
| Synth engine, melodic | synth | plays notes across the keyboard | sub (exists), FM, sampler |
| Synth engine, rhythmic | drum | one sound per key | drum sampler, analog kit |
| Effect | on a synth, or in the master rack | processes stereo audio | delay, EQ, drive, compressor |
| Multitrack | tape | multitrack recording and arrangement | tape, tracker, clip launcher |
| Recorder | COM | the final stage of the audio chain: records the master | plain WAV, tape emulation |
| Input | mic | brings audio in | mic, line in, FM radio |
| Sequencer | sequencer | generates notes for an engine | endless, pattern, arpeggiator |
| LFO / modulator | on a synth or effect parameter | moves parameters over time | sine LFO, random, envelope follower, tempo-synced |

**Stacks** (the owner's direction, 2026-11-30). LFOs and effects are added
as stacks: a list UI where modules are added, removed, reordered and
bypassed. The same list pattern works for a synth's effects, its LFOs and
the master rack. Each entry shows its CPU cost, and the stack warns before
the audio budget is exceeded (system-budget.md). It's part of the UI kit
(ui-kit.md) and of M4.

The master bus key opens an effects rack: master EQ, compressor, drive, all
ordinary effect modules.

**Settings** (the owner's direction, 2026-11-30). shift + help opens the
settings menu: one list of settings pages, each its own small module. The
safe-area finder (E42) is the first. Others to come include display
brightness and dimming, MIDI, USB mode, the metronome's sound, and
developer options. Any module can add a page through the same API, and
settings are kept across restarts, with the whole setup (E131, E132). Modules
with settings list them on the settings page (E138).

Global services are part of the core, not modules:

- the metronome and tempo;
- help (hold the help key, and the current module shows its controls);
- the battery;
- volume.

## Milestones

| | Milestone | Plan | State |
|---|---|---|---|
| M1 | One synth engine, measured | [m1-synth-engine.md](m1-synth-engine.md) | done except the polyBLEP default |
| M2 | Boot and screen on the device | experiments E14–E35 | done: JimOS boots, draws the 320x160 window, serves USB, restarts into TE-BOOT |
| M3 | Hardware baseline (power, battery, keys, sound) and the developer loop (log, crash report, run over USB, the simulator) | [m3-hardware-baseline.md](m3-hardware-baseline.md) | done (E36–E103): installed releases since AUDIO1, up to SOUND24 (2026-12-06: memory by role, E145-E153, the groove). **Open:** the main loop's key-expander and sensor reads still wait on I2C (2.0-2.2 ms and 2.6-2.8 ms worst a pass); the encoder's read no longer does (M3.7, E181), the rest goes the same way |
| DX | The simulator, the `jimos` CLI and MCP server, op1emu as the exact tier | [developer-experience.md](developer-experience.md) | done for daily work: `jimos-sim` and its sessions, `jimos run/log/do/screenshot/crash`; the MCP server not yet |
| UI | The UI kit: widgets, layout, binding, theme, guidelines | [ui-kit.md](ui-kit.md) | in use: lists, bars, help with icons (E104), empty states, columns |
| M4 | The module platform: one very simple module per type, and the shared primitives | [m4-modules.md](m4-modules.md) | done: the module ABI (6, ADR 0009; now 7, ADR 0012), the slot graph and stacks (ADR 0008), the guard; loading modules from disk is still to come |
| M5 | Pretty much stock parity: sampler, presets, envelope and play mode, tempo and two sequencers, mixer, album, delay, reverb, LFO | [m5-stock-parity.md](m5-stock-parity.md) | built 2026-12-03 (E110, SOUND12); the owner's polish in SOUND13 ([m5-polish.md](m5-polish.md)), and since in the tape, mixer and help (E133, E137, E138) |
| M6 | Storage that survives a restart: the NAND, its experiment and safety review (SAFETY.md S3), then presets, samples, album and settings kept | [m6-storage.md](m6-storage.md) | done (E114-E117, SOUND15): the store kept across restarts, a backup and restore across updates. Its region-A store is history: M7 gave JimOS the whole storage area (ADR 0011) |
| M7 | The whole hardware: the storage (one filesystem JimOS owns, ADR 0011) and **disk mode** (the drive's files on a computer over USB, where files are managed; the storage page points there), USB MIDI and audio, the accelerometer, input gain, idle for battery life, the FM radio (the owner, 2026-12-03: "unlocking the full hardware for JimOS") | [m7-full-hardware.md](m7-full-hardware.md) | under way. Done: the storage as one filesystem JimOS owns, real files (ADR 0011, E134-E136; released in SOUND22), the sample library over the whole drive (E139), the album saved as it records (E129), USB MIDI (E128), the accelerometer for modules, input gain. Disk mode built (E159, tested on the unit from RAM; in the next release). Open: USB audio, the line jack's detection, idle, the FM radio |
| ABI 7 | Core state: one read-only state (transport, input) changed only by actions any module posts, through a reducer; no module kind with a private door into the core (the owner, 2026-12-04) | [core-state.md](core-state.md), [ADR 0012](https://github.com/Spittal/JimOS/issues/12) | done 2026-12-05: E141; the library's take as an action (E142); a swapped module's state back in fast memory, and memory by role (E140, E144, ADR 0013). The module developers' guide is M8's |
| USB HS | USB high speed (480 Mbit/s): first the evidence that the unit negotiates it, then the driver (endpoints 5–7, anomaly 05000483), a live screen stream, USB audio on it, and `jimos record` (a video of a session: screen, sound, keys; in the simulator first) (the owner, 2026-12-05) | [usb-high-speed.md](usb-high-speed.md) | planned 2026-12-05 |
| M8 | Modules from disk: the `modules` folder in disk mode, hot reload for developers; the module developers' guide (it must teach the core state: core-state.md, task 11) | [m4-modules.md](m4-modules.md) | to be planned |
| M9+ | More engines, effects and sequencers | to be planned | |

Storage (M6) came first because without it every preset, sample and album
recording was lost at restart. The whole hardware (M7) is under way now, the owner's
choice: JimOS should reach everything the OP-1 has. Modules from disk (M8) need
its larger storage too.

## Decisions

Taken by the owner, 2026-11-30:

- **UI and UX decisions follow the stock firmware and its manual** (the owner,
  2026-12-03): when in doubt, do what the OP-1 does (the guide v2.2 in
  `local/datasheets/`), the JimOS way only where the owner has chosen it.

- **License: MIT** (LICENSE).
- **Modules:** a `modules` folder in disk mode for users, a folder in it per
  slot kind (the name and the folders: the owner, 2026-12-02), and hot
  reload on the device for developers (m4-modules.md).
- **"Multitrack"** is the tape key's module type. "Recorder" (COM) stays a
  working name.
- **The UI kit:** one public library every module draws with (ui-kit.md).
- **Settings live behind shift + help:** a menu of settings pages, which are
  modules too, starting with the safe-area finder.

- **Developer commands over USB** (run from RAM, push a module, inject
  input): SAFETY.md S5.

Waiting:

- **Windows.** The owner works on macOS, but many OP-1 owners use Windows.
  The simulator, the CLI and the toolchain must get there; it's planned for
  later, so meanwhile avoid choices that would block it (POSIX-only tools in
  the developer path, macOS-only libraries).
