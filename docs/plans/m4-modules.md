# M4: The module platform

**Status:** a plan, 2026-12-01 (M3's keys, sound, sound in and `jimos run` work). The order below; each step
sim-first (ADR 0006), then on the unit, logged in docs/experiments.

**The signal flow and the kinds of slot** (channels, note effects, the clock, global modulation, the master and the
recorder) are in [signal-flow.md](signal-flow.md), the owner's direction of 2026-12-02. It supersedes the slot chain
sketched below where they differ.

## The order

| # | Step | Done when |
|---|---|---|
| 4.1 | *Done (2026-12-01).* **The module ABI** (ADR 0007): one descriptor for every kind (synth, effect, input, tape...): its kind, parameters (name, range, how shown), help lines, state, and the audio callback with an input and an output (a synth ignores its input; an effect processes it). The engine ABI (v1) becomes its synth case. | the header and the ADR; `sub` and `sine` ported, goldens unchanged |
| 4.2 | *Started (2026-12-01): the synth slot's module named on its bars with its own starting values, its help lines on help, an optional draw; the chain of slots comes with 4.3.* **The host**: slots in a chain (synth, its effect, the master rack, out), the four encoders bound to the slot on screen, help drawn by the core from the module's declaration, parameters drawn by the UI kit | the shell's synth mode is `sub` in a slot; session tests |
| 4.3 | *Started (2026-12-02): the module, `modules/drive` (E94): golden, block-size invariance, 2.5% of the audio budget (simulator); then a six-band EQ, `modules/eq` (E96), analog-matched with a spectrum analyser on the shared FFT and ABI 3's idle (E97): 0.4% flat, about 2% a moved band; the slots they go in are 4.2's.* **The first effect** (a drive), in the synth's effect slot and the master rack: one ABI in both | sessions, a golden hash, the unit |
| 4.4 | **Per-module CPU meters** (M3.8): cycles per module in the audio interrupt, in the log and `jimos top` | the unit's numbers |
| 4.5 | *Needs code space first: L1 instruction memory held 47.3 of 48 KB at -O3 (M4.2); the cold code at -Os/-O2 freed 8 KB, but modules need more: the instruction cache (16 KB of L1 as cache, CPLBs) and code in SDRAM, measured against the video underrun (E40, E63).* **Module files and `jimos push`**: our relocatable format (manifest, imports by name from the core's export table, CRC); the simulator loads the same modules as shared libraries | `sub` pushed to the unit into RAM and played |
| 4.6 | **Hot reload and isolation**: swap at a block boundary keeping state; a module that faults or overruns is unloaded and named, the OS keeps running (E69's crash handler, per module) | a push while playing; a deliberately faulting module |
| 4.7 | *The drum voice (2026-12-02, E98): the drumsynth, `modules/drumsynth`, 24 keys of eight controls (SIM's layout), and the core's drum slot; in the simulator, not yet the unit.* *The tape first (the owner, 2026-12-01): the original OP-1's tape, every feature in its guide, to find the platform's limits; [tape.md](tape.md).* **The rest of the first modules**: drum voice, input (mic: meter, gain, monitoring), tape in RAM, recorder, sequencer, LFO and modulation routing (with the core's tempo service and MIDI clock), PO sync | each with its session and unit check |
| 4.8 | **The developer kit**: `jimos new`, `jimos dev`, `jimos check`, the getting-started guide | a new module from nothing to sound on the unit in under fifteen minutes |
| 4.9 | *Started (2026-12-01): shift + help opens a settings list (blue scrolls, orange edits, a blue click goes back, an orange click the next page): screen timeout (30 s), force simple synth view, and the safe-area finder (an orange click on its row).* **Settings pages** (shift + help) | the page list in the simulator |

## Goal

The goal is one very simple module of each type, written only against public
headers, together with the primitives and tools other developers will reuse.
The simple modules aren't the point. They prove the API, and they are the
examples a new developer copies.

| Type | First module | Proves |
|---|---|---|
| Synth, melodic | `sub` (exists), with a UI | the engine ABI with parameters, a UI and help |
| Synth, rhythmic | a minimal drum voice per key | the per-key sound model |
| Effect | a simple delay or drive | one ABI for a synth's slot and the master rack |
| Multitrack | a 4-track tape in RAM | transport, tracks and the playhead |
| Recorder | the master recorded to RAM, played back | the end of the chain |
| Input | the mic, with level, gain and monitoring | the input path the core passes to modules (M3.15: the codec ADC, SPORT0 receive) |
| Sequencer | a plain endless-style step recorder | note generation, tempo and sync |
| LFO / modulator | a sine LFO bound to any parameter | modulation routing, tempo sync |
| Sync | pocket-operator sync (a click on the left channel, the mix on the right) | a module shaping the master out; the owner's call, 2026-12-01: PO sync is a module, not the core's |

Tempo and MIDI clock (in and out, as the original OP-1's beat-match and sync modes) belong to the core's tempo
service, which every sequencer, tempo-synced LFO and the tape share.

## How modules get onto a unit

The owner's direction (2026-11-30) has two parts:

- **For users,** a `modules` folder (the idea is Opus's `mods` folder; the name
  is ours, the owner, 2026-12-02): copy module files onto the disk in disk
  mode, and they load.
- **For developers,** hot reload on the device with no restart.

Both use one file format, the **module file**:

- position-independent by relocation;
- a manifest (id, type, ABI version, name, the controls it uses, help text);
- imports by name from the core's API;
- a CRC.

It's our own format. Opus's documentation shows the idea is sound (relocate,
link by name, refuse with a reason), but none of its code is used (ADR 0005's
clean-room rule).

There are three delivery paths, in the order they become possible:

| Path | Needs | Persists | Reload without a restart |
|---|---|---|---|
| `jimos push x.jmod` over USB into RAM | M3.3's channel (the S5 change) | no: gone at power-off | yes |
| Bundled into the firmware package (`mkpkg` adds module files as data blocks; TE-BOOT installs them with the image) | nothing new: TE-BOOT already writes the package | yes | no: reinstall |
| The `modules` folder on disk | the storage milestone (NAND filesystem, USB mass storage; S3) | yes | yes: on eject, changed modules reload |

Push is first because it is the developer's loop and needs no NAND.

### The `modules` folder

One folder per slot kind (the owner, 2026-12-02), named after the module kinds in `jim/module.h`, so a user sees
at once where a file goes:

```
modules/
  synth/      synths, drums and samplers (JIM_MODULE_SYNTH)
  effect/     inserts and master effects: one module works as either (JIM_MODULE_EFFECT)
  input/      mic, line in, the sample library (JIM_MODULE_INPUT)
  note/       arpeggiators, sequencers (JIM_MODULE_NOTE)
  modulator/  LFOs, envelopes (JIM_MODULE_MODULATOR)
  tape/       multitracks (JIM_MODULE_TAPE)
  mixer/      (JIM_MODULE_MIXER)
  recorder/   (JIM_MODULE_RECORDER)
  clock/      (JIM_MODULE_CLOCK)
  utility/    settings pages (a module type still to come: "Settings pages" below)
```

- The manifest's kind decides, the folder must agree: a module in the wrong folder isn't loaded, and the log and
  the screen say which folder it belongs in (refuse with a reason, never guess).
- The OS creates the empty folders, so the layout is visible on a fresh disk.
- Files directly in `modules/` or in an unknown folder are ignored with a log line.

### Hot reload

The engine ABI already makes this tractable, because **modules own no
memory**: the host allocates their state. Reloading a module is:

1. Load and relocate the new code beside the old.
2. Check its manifest and ABI version.
3. At an audio-block boundary, the audio interrupt swaps the pointers.
4. Old code is freed one block later.
5. State is kept if the module's declared state layout version is unchanged,
   and otherwise zeroed and re-initialised (a click, not a crash).

The simulator does the same with shared libraries, so the loop is the same
on the Mac and the unit.

### Isolation

A module that faults or overruns its audio deadline is unloaded and named in
the log and on screen, and the OS keeps running. Opus has the same "skipped:
crashed" behaviour, and it's what makes hot reload safe to use all day. The
Blackfin's memory protection (CPLBs) can keep a module out of the core's
memory. Whether that's worth its cost is to be measured.

## What every module gets from the core

- **Its contract.** A descriptor with a type, ABI version, name, and state
  size and alignment. The host owns memory and time, as the engine ABI does
  today.
- **Four encoders.** These are the OP-1's constant, and the same rule as
  today's four parameters.
- **Help.** Each module declares what every control does. Holding the help
  key shows it, drawn by the core so it looks the same everywhere.
- **The UI kit** ([ui-kit.md](ui-kit.md)): widgets, layout, encoder
  binding, theme and the guidelines, so every module looks and behaves alike
  and its screen is testable as data.
- **Services.** Tempo, the metronome, the transport, the battery and volume.
  Modules read these and never own them. They are one read-only state the core
  owns; a module that wants one changed posts a request and the core's reducer
  decides what it does, the same for every module (architecture.md, principle 6;
  the owner, 2026-12-04: what we yearn for, not a dogma, and what makes JimOS a
  stable platform). ABI 7 brings the rest of the services to this shape
  ([core-state.md](core-state.md)).
- **Logging and meters.** `jim_log` goes to `jimos log`, and the module's CPU
  share shows in `jimos top` (M3.1, M3.8).

## The developer kit

- **`jimos new <type> <name>`:** a working module from a template, with a
  test.
- **`jimos dev`:** watch, rebuild, push, and stream the log, against the
  simulator or the unit.
- **Tests:** a golden hash and a block-size invariance test for every audio
  module, run on the host and in the Blackfin simulator (today's pattern), in
  the module's own folder ([modules.md](../modules.md), E214).
- **The module's folder and manifest** (landed, E214): `module.json` in every
  folder, checked against the descriptor; `jimos module list|info|test|check|build`
  ([modules.md](../modules.md), ADR 0016).
- **`jimos check`:** the ABI version, the imports against the core's exports,
  and the real-time rules (no blocking calls in audio callbacks, enforced by
  the import list).
- **A getting-started guide** that goes from nothing to a module making sound
  on the unit, in under fifteen minutes.
- **A chapter on the core state** (the owner, 2026-12-04: not to be missed when
  the full docs are written): state down, actions up; reading it, posting,
  requests that change nothing, rate and tempo, state against capabilities.
  What it must cover is listed in [core-state.md](core-state.md), task 11; its first draft is there, "For module
  developers".

## Settings pages

shift + help opens the settings menu, a list of pages (roadmap.md). A
settings page is a module type of its own:

- a name, a draw and an input handler;
- its values, which the core saves once storage exists.

A module's own settings (the tape's stop inertia) are part of the module
contract since 2026-12-04 (`settings`, `setting()`, `JIM_EVENT_SETTING`): the
settings page lists every loaded module that has some, the module keeps the
values in its state and its save and load keep them.

The safe-area finder (E42) becomes the first page. The menu itself is a UI
kit list (the same widget as stacks).

## Stacks: LFOs and effects

A synth's effects, its LFOs and the master rack are stacks: ordered lists of
modules. The UI kit gets one list widget (add, remove, reorder, bypass,
select to edit) with each entry's CPU cost shown. The stack refuses or warns
before a new entry would exceed the audio budget, using the measured cost
per module (M3.8's meters). This is the owner's request, 2026-11-30.

## Open questions

- **Stack limits.** Fixed slot counts or limited only by CPU, and how a
  warning looks before a stack would exceed the budget.
- **Multitrack and recorder memory.** RAM only until storage exists. 64 MB of
  SDRAM, shared with everything else, holds at most about 3 minutes of four
  mono 16-bit tracks (about 1 minute of four stereo 24-bit tracks). A
  stock-length tape needs storage.
- **Module memory protection:** the CPLBs' cost against the safety they buy.
