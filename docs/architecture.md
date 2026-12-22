# Architecture

## Principles

1. **High cohesion, low coupling.** Each module does one thing and depends only on
   the modules below it. `tools/check_layers.py` enforces the rules below on every
   `#include`.
2. **Same code, every target.** Everything below `platform/` is portable,
   freestanding C17: no libc beyond `<stdint.h>`-class headers, no heap, no
   floating point. It builds unchanged for the Mac and for the Blackfin.
3. **Bits, not vibes.** Fixed-point semantics are exactly specified, so host and
   device output is bit-identical. Golden tests prove it on both.
4. **Measure, then optimise.** Every performance claim has a benchmark behind it.
5. **Safety is code.** See [SAFETY.md](../SAFETY.md).
6. **One state, read by all, changed by asking** (the owner, 2026-12-04). What the whole system shares (the tempo
   and transport, the input) is one state the core owns: every module reads it, none writes it. A module that wants
   it changed sends a request, and the core decides what the request does to the state, in one place, the same way
   for every module. No kind of module gets a private door into the core. This takes its cue from Pinia and Flux
   (read-only state, named actions, a reducer) without being dogmatic about it: it is what makes JimOS a stable
   platform to build on, because a new module can only ever do what any other module could, and every change to
   shared state can be tested as state in, request, state out. Where the code doesn't yet work this way it is a
   debt to pay down ([issue #56](https://github.com/Spittal/JimOS/issues/56)), not a pattern to copy.
   What the OS shows and acts on follows the same way (ADR 0017, the owner 2026-12-08): facts are the core's
   *signals*, fed by whoever knows them (the state, the platform's jacks and battery); views read them as they draw
   and the screen is drawn again when any changed; what a change does beyond the screen is an *effect* registered
   against the signal. No sender knows which page is showing.
7. **Audio first, the screen a close second** (the owner, 2026-12-07). Audio is never late: its interrupt preempts
   everything, and nothing may delay it. The screen comes right after, nearly as important: every animation steady at
   the panel's full rate, 42 a second (it refreshes at 42.3 Hz, E179), through one drawing system
   ([drawing.md](drawing.md), [issue #31](https://github.com/Spittal/JimOS/issues/31)). So the screen takes every
   resource audio doesn't need: the whole main loop between audio's interrupts (`FRAME_SHARE` 1, E170), L1 for
   drawing's hot code and state, the data cache written back for drawing's memory (E171). Storage, USB and the rest
   fit around the two; they wait, the picture doesn't. Don't hold the screen back "to be safe for audio" without a
   measurement that shows audio suffers: the old habit was to give drawing a quarter of the loop and SDRAM, and the
   screen was choppy for it. When the two truly conflict (one L1 buffer, one cycle budget), audio wins, and the
   screen's cost is measured and logged so the trade is visible.
8. **A solid core, and everything a module touches is a service** (the owner, 2026-12-09: "this is the whole
   architecture"; [ADR 0020](https://github.com/Spittal/JimOS/issues/20)). The core owns the hardware, the shared
   state and the screen. A module is a file that reaches none of them directly: whatever it reads or asks for comes
   through a service in its config (`transport`, `time`, `power`, `input`, `output`, `radio`, `samples`, `log`,
   `storage`, `midi`...), each with the same three parts: state to read, requests the core checks and carries out,
   and a change signal (ADR 0017) that redraws whoever shows it. A module declares the services it uses in its
   manifest, and has exactly those (ADR 0020 as amended, E276). So:
   - a new hardware feature or system fact is a new service, never a field or an action every module sees, and never
     a private pointer for one kind of module;
   - JimOS's own modules use exactly what a third party's would: if ours need something no service gives, the
     service is missing, and that is what gets built;
   - the core runs with no module at all (ADR 0018), and no module's name appears in it.

   Beside services a module uses two other things (ADR 0020, 2a). **Libraries** are pure code working on the module's
   own memory: `core/dsp` (oscillators, the FFT, filters, envelopes, voices, samples), `core/gfx` and the UI kit;
   free to every module, no capability, and where performance work goes (one tuned kernel serves them all). **The
   contract** is what the core calls: `process()`, `draw()`, the descriptor. The test for library or service: could
   two modules using it at once affect each other or the unit? The screen is drawn through the contract with a
   library: the core calls `draw()` with a canvas it lends for that call, the UI kit writes into it, and the core
   alone decides how it reaches the panel.

## Layers

```
   platform/host   platform/sim   platform/bfin-sim   platform/op1
          \             |  (jim/hal.h, jim/os.h)  |          /
           +-------------------- tests, bench, tools --------+
                                     |
                                  core/os  ------------------+
                                /    |    \                  |
                         core/ui  core/hal                   |
                              \    |                         |
                              core/gfx      modules/* -- core/engine
                                                \           |
                                                 +---- core/dsp
```

| Module | Responsibility | May include |
|---|---|---|
| `core/dsp` | Fixed-point types and operations, oscillators, tables | itself |
| `core/engine` | The engine ABI: descriptor, events, parameters | dsp |
| `modules/<name>` | One instrument each; never another engine | dsp, engine |
| `core/gfx` | Drawing: canvas, rectangles, the font (7 high, proportional), formatting | itself |
| `core/hal` | The hardware layer's interface (`jim/hal.h`, implemented by each platform) and the control names (`jim/input.h`) | gfx |
| `core/ui` | The UI kit: widgets, theme, the record of what was drawn ([issue #30](https://github.com/Spittal/JimOS/issues/30)) | gfx, hal |
| `core/os` | The JimOS core: platforms drive it through `jim/os.h` (ADR 0006) | dsp, engine, gfx, hal, ui |
| `platform/*` | Everything target-specific | anything |

Portable modules may use only freestanding headers: `stdint.h`, `stddef.h`,
`stdbool.h`, `limits.h`, `stdalign.h`, `stdnoreturn.h`.

## The module contract

`core/engine/include/jim/module.h` is the most important file in the project:
one ABI for every module kind, synths, effects, input and the rest (ADR 0007;
it was the engine ABI, `jim/engine.h`, until M4.1). Its key properties:

- **Modules own no memory.** They declare `state_size` and `state_align`; the host
  places the state (in L1 when it fits) and zeroes it.
- **The host owns time.** It splits process calls so every event lands on
  its exact frame (the core's audio path; in a module's tests the runner, test
  support in `tests/support/runner` with its scenarios, the named event
  timelines the golden renders share). Modules only ever see event, process, event, process. A test
  proves output is identical for any block size.
- **Q31 stereo, 44.1 kHz, in and out.** process() reads its input (null when the
  slot has none; a synth ignores it) and overwrites its outputs; in place is allowed.
- **Controls.** Eight parameters (0-3 the encoders, 4-7 shift + the encoders) and
  eight taps (the encoders pressed, 4-7 with shift), each named (12 characters at most);
  unnamed means unused.
- **Help and screens.** Up to four help lines; the core draws a standard screen
  from the parameters unless the module supplies `draw`: the UI kit's blocks, a
  row for the encoders and one for the shift layer, or the module's `visual`
  above the encoders' row ([issue #30](https://github.com/Spittal/JimOS/issues/30), "Blocks").
- **Four parameters**, one per encoder, Q15 from 0 to `Q15_MAX`.
- **Versioned.** A mismatched `abi_version` is refused, never guessed at.
- **Shared state is read, not written** (principles 6 and 8; ADR 0012, ADR 0020). A module reads the states of the
  services it was given (`config->transport->state`, `config->input->state`) and asks for changes through their
  requests; the core carries each as an action and its reducer applies them. It never holds a pointer it writes into the core through. ABI 6's doors (`clock_out`, the
  multitrack's `cue`, `input_gain`) are gone ([issue #56](https://github.com/Spittal/JimOS/issues/56)). Don't add another.

## Test tiers

| Tier | Runs | Proves | Speed |
|---|---|---|---|
| Host | native tests, WAV renders | logic, sound, golden output | instant |
| Simulator | `jimos-sim` sessions (the core's in `tests/ui/`, a module's in its folder): the whole OS, headless | UI, input handling, golden screens, the log | instant |
| Blackfin simulator | the same tests via `bfin-elf-run` | bit-exactness on the real ISA; cycle estimates (see below) | seconds |
| Hardware | the device | the truth: cache and SDRAM timing, analogue audio | rare, gated by SAFETY.md |

### What simulator cycle counts mean

`bfin-elf-run` charges one cycle per instruction or parallel bundle, plus
fixed costs for taken branches, calls and multi-register push/pop
(`interp_insn_bfin` in GDB's `sim/bfin/bfin-sim.c`). It models no pipeline
stalls (multi-cycle multiplies, a data register feeding an address register),
no cache and no SDRAM latency. So its counts are an **instruction-level
estimate**, not a bound in either direction.

Measured on an OP-1 (E11, M1.6), same instructions, data in L1, warm cache:

- GCC-compiled engine code: device within about 1% of the simulator (some
  blocks slightly under: the simulator's branch costs are pessimistic).
- A hand-written kernel with a pipeline hazard: 18% over.
- Code fetched from SDRAM with a cold cache: a fixed several thousand cycles
  a block on top (7-9K for the sub engine inside TE's audio interrupt).

Practical consequence: simulator figures are trustworthy for compiled code
kept in L1. Every hand-written assembly kernel needs a device measurement,
because stalls are invisible here: run it on the unit in a real workload and read the unit's own report with
`jimos perf capture` (E373). The core's DSP has none today: C on `jim/dsp/fixed.h`'s operations, whose inline
instructions the compiler schedules, came out as fast as the FFT's hand-written stages (E468).

Hand-written assembly also keeps rules that a script checks (`tools/check_asm.py`, in `jimos check` and
`jimos module build`; issue #118). Each routine declares itself in a comment
(`@jim-asm symbol=... stack=... reference=... test=...`) and has a C reference that a test compares it with, bit for
bit, in the Blackfin simulator. On every path to `RTS` it leaves R4-R7, P3-P5, FP and RETS as it found them, every
`L` register zero, no hardware loop armed, and `ASTAT`'s rounding mode unchanged. It uses no system instructions,
registers or memory-mapped register constants, moves SP only by push, pop, `LINK` and `SP += constant` (never past
its declared stack), and keeps to `.text` and `.rodata`. The system code (`crt0.S`, `crash_entry.S`,
`isolate_entry.S`) is exempt by path.

## Decisions

Recorded as [GitHub issues labelled `decision`](https://github.com/Spittal/JimOS/issues?q=label%3Adecision), titled
`ADR NNNN: ...`, where NNNN is the issue's number: ADR 0019 is #19. One decision an issue, closed once
decided; a newer ADR supersedes an older one.
