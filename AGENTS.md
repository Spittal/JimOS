# JimOS: guide for AI agents

JimOS is an open-source, from-scratch firmware for the original Teenage
Engineering OP-1 (ADSP-BF524 Blackfin, 400 MHz, no FPU). Read README.md for the
vision and docs/architecture.md for the structure.

## Read first, always

**[SAFETY.md](SAFETY.md).** Two goals: never damage the hardware (no chip
pushed past its limits), and TE-BOOT always works (COM at power-on reaches it,
and it can install firmware). JimOS is a first-party OS: it owns the storage
(ADR 0011) and never plans around another firmware. Never write code that references OTP
or the NAND controller, or the I²C controller, GPIO ports or pin functions
outside the files the rules allow. Never create a tool that writes to a device
or a `/Volumes/` path (the exceptions: the restart request and the developer
commands to a running JimOS image, SAFETY.md S5). Copy a package or plugin to
the unit's disk only when the owner asks, with S5's procedure. Chip writes
need evidence (SAFETY.md S4); a power device's inferred value, a new driven
pin (S8) or a hardware write from an Opus plugin (S9) needs the owner's
approval. Never commit anything from `local/`. If a task seems to need
anything else covered by the rules, stop and ask the user.

## Read the manual before experimenting

Before code or a device test that touches a chip or a core feature (registers,
reset, interrupts, caches, DMA, a peripheral), read what its manual says, and
cite the chapter and page in the comment and the experiment entry. The PDFs are
in `local/datasheets/`; `grep` their text copies in `local/datasheets/text/`.
[docs/hardware/references.md](docs/hardware/references.md) is the index.

The manual predicts, the unit confirms. TE's own behaviour stays the evidence
for writes (SAFETY.md). A device test that fails often means a page wasn't
read.

## Working in parallel

Working in the main checkout, commit to `main`: no branch, no worktree (the owner, 2026-12-07). Only an agent working
beside another takes a worktree (`scripts/worktree.sh NAME`), removed with its branch once merged. Read
[docs/parallel.md](docs/parallel.md) first:
- **Lanes** own files.
- **The module ABI** is frozen before modules fan out.
- **The unit has one holder at a time.** Every `--target device` command takes or renews the unit's claim, and
  is refused while another agent holds it. `jimos device status` shows who has it. Don't break someone else's
  claim. Without the unit, work in the simulator and hand a device check to the Platform lane.
- **Nothing on the unit is kept until JimOS 1.0.0** (the owner, 2026-12-11: "nothing here I want to keep"): a
  tape, a recording, a setting or a preset on the unit may be made, changed or erased for a test without asking.
  SAFETY.md is untouched by this: TE-BOOT, the chips' limits, bad blocks and the copy procedure stand as written.

## Commands

```sh
./jimos test                # the core's simulator sessions (tests/ui/*.jss): the whole OS, headless, on the test modules, against goldens
./jimos module list         # every module (ADR 0016): id, version, kind, ABI; info DIR|ID, test DIR (--device: in the Blackfin simulator too), check DIR, build DIR; install|remove|push --target device|sim (ADR 0018)
./jimos module bench gears [--out run.json]   # what a module costs as the unit runs it: its .jmod in the core in the Blackfin simulator, every setting at each end, its screen (E404); DIR, ID or FILE.jmod
./jimos ui --do "press drum; turn enc1 5"        # what is on screen, as JSON
./jimos screenshot out.png --do "down help"     # the screen as a PNG (look at it)
./jimos record out.mp4 --do "press drum; down c4; wait 1s; up c4"   # a video: the screen in a drawing of the unit, keys lit, the sound
./jimos record out.mp4 --target device [--for 30] [--frameless]   # the unit as it plays (macOS: screen, USB sound, keys, turns); until Ctrl-C; --frameless: the screen alone at 4x
./jimos watch [--scale N] [--no-sound]   # the unit live on the Mac: its screen in a window (42 a second, E190), its USB sound out loud; until Ctrl-C
./jimos sim                 # the simulator, commands from stdin (usage: platform/sim/main.c)
./jimos log --target device --once    # a running jimos-os image's log over USB (--json)
./jimos run build/bfin-sim/platform/op1/jimos-os.ldr   # build, safety check, package check, then run it from RAM (E45; S5)
./jimos log --target device --for 20   # follow the unit's log for 20 s (--once: what's there now)
./jimos do "down c4; wait 500; up c4; turn enc1 5"   # input events to the unit over USB (E61; S5)
./jimos screenshot out.png --target device   # what the unit shows, as a PNG (E64; reads only)
python3 -I tools/screen_stream.py 10 --png last.png   # the unit's screen streamed over USB, whole frames (E188)
./jimos crash --target device   # the last crash the unit recorded, decoded with the ELF's symbols (E69; reads only)
./jimos ls samples              # the unit's files (ADR 0011): ls PATH, pull PATH OUT, push FILE PATH, rm PATH (S5)
./jimos backup out.tar          # every file but /OP1_vdk.ldr into a tar (--all: it too); restore IN.tar puts them back
./jimos clock --target device   # the unit's date and time beside the computer's (reads only); clock set ["YYYY-MM-DD HH:MM:SS"]: set it (E278; S5, S11); --target sim too
./jimos module new hum [--kind KIND] [DIR]   # a working module of any type but tape, mixer, recorder, in its own folder (docs/modules.md, "Your first module"); build, test, push DIR
./jimos module push DIR --target sim   # into the folder jimos sim, ui, screenshot and record watch (remove ID --target sim); jimos test never sees it
./jimos sdk export DIR          # the module SDK: headers, export table, toolchain, jimos-module (build anywhere)
./jimos sdk check --all         # every module copied out, built and tested (C tests, sessions) with the SDK alone: which pass (~30 s)
./jimos perf capture run.json   # the unit's 10 s report lines as a run (reads the log only); perf sim: the cycle benchmark's; perf diff A B (E373)
python3 -I tools/synths_report.py LOG   # a jimos-os-synths run's log as a table: each synth at rest, one note, eight (E398; reads a file)
./jimos device status           # who holds the unit; claim [--for MIN] [--note TEXT], release (docs/parallel.md)
scripts/worktree.sh NAME        # a worktree ../jimos-NAME on branch lane/NAME, for a parallel agent
scripts/check.sh            # ~11 s warm: safety, layering, tables, host build + tests, Blackfin build (before every commit)
scripts/check.sh --device   # also the core's Blackfin simulator tests and benchmark (the test modules, and a module's own only if its folder asks: DEVICE_CHECK), only those whose program changed (15 s with none; about 40 s after a core/ change): core/ changed, releases; for a module alone, its author's choice
scripts/check.sh --device --full   # every one of them again (~40 s on 14 cores); with --modules, every module's Blackfin tests too (~3 min): milestones
cmake --preset host && cmake --build --preset host && ctest --preset host
./build/host/platform/host/jimos-render chords out.wav gears 3=20000   # engine: gears (default), toad, collage, sink, hottub, bricks; INDEX=VALUE sets a parameter (gears' 3: grind)
python3 -I tools/audio_stats.py out.wav                     # levels, clipping, DC, stereo, brightness
./build/host/platform/host/jimos-osc-probe 84 /tmp/saw      # bare oscillators, then audio_stats.py --tone
python3 -I tools/mkldr.py check x.ldr   # LDR structure and header checksums
python3 -I tools/mkpkg.py build x.ldr build/pkg/JIMOS.OP1   # package (S2); check / release too
```

## Git

- Agents commit and push to `main` as they see fit; no need to ask. Before a
  commit: `scripts/check.sh` passes (about 11 s) and the experiment log is
  current. `scripts/check.sh --device` (the Blackfin simulator tests whose
  program changed: about 40 seconds for `core/`) too when `core/` changed, and
  before a release. A change to a module alone doesn't need it (the owner,
  2026-12-12: every module equal): the Blackfin simulator is a tool its
  author may use (`./jimos module test DIR --device`, seconds). The safety
  nets, the bursttest and `--full` are for big milestones only
  (docs/first-flash.md).
- Changes to SAFETY.md, `tools/check_safety.py` or `panel_sequence.def` go in
  a dedicated commit that explains the change and its evidence. Allowlist and
  read entries may go with the code that needs them, each citing its source
  (SAFETY.md, "Changing these rules").
- Never commit anything from `local/`, TE material, or a unit's personal data
  (device ids, OTP contents). The license is MIT (LICENSE).

## Rules for code

- **Layers:** dsp ← engine ← engines ← platform. Check with
  `tools/check_layers.py`. Engines never include other engines, the tests' runner or a platform.
- **Portable code** (core, engines) is freestanding C17: only
  `stdint.h`, `stddef.h`, `stdbool.h`, `limits.h`, `stdalign.h`. No heap, no
  floating point, no 64-bit multiplies in DSP paths (they become `__muldi3` calls).
- **Fixed point** goes through `jim/dsp/fixed.h`. New operations need exact
  semantics, edge-case tests and a sweep against a 64-bit reference
  (`tests/support/reference.h`).
- **Golden hashes**, where a test has them, change only on purpose: render and
  inspect the audio, then update the constant and explain why in the commit
  message.
- **Performance claims** need a measured number, and say which kind it is. A module's cost: the unit's meters
  (`jimos perf capture` with it installed) decide; `jimos module bench` is the quick look, the simulator running the
  module the way the unit does (E404; module code on the unit runs 1.1 to 1.25 times its cycles, E398). The core's own
  cost: the benchmarks in `bench/`, against `bench/baseline/core-sim.json` (`jimos perf sim --only core`, `perf diff`).
  Simulator cycles are an instruction-level estimate with no cache, SDRAM or stall model: compiled code in L1 matched
  the device within 1% (E11), a hand-written kernel ran 18% over, so measure new assembly kernels on the device
  (docs/architecture.md, "What simulator cycle counts mean"). `bench/` holds the core's benchmarks only: a module is
  never given a file there.
- **Generated files** (`core/dsp/src/tables.c`): edit `tools/gen_tables.py`, rerun it.
- **Shared state is read, not written** (docs/architecture.md, principle 6): a module reads the core's state and asks
  for changes; the core decides. Never give one kind of module a private pointer into the core
  (ADR 0012; docs/plans/core-state.md, "For module developers").
- **Everything a module touches is a service** (docs/architecture.md, principle 8; ADR 0020; the owner, 2026-12-09:
  "this is the whole architecture"). A module needs something from the OS or the hardware: it comes through a service
  in its config (state to read, requests the core carries out, a change signal), declared as a capability in its
  `module.json`. Never add a field to the shared state, an action, a flag or an export for one module's need; never
  name a module in the core; if JimOS's own module needs what no service gives, build the service.
- Names: `jim_` prefix, `snake_case`, one module per directory, public headers under
  `include/jim/...`, private headers next to the sources.

## Writing a module

Every module is equal (the owner, 2026-12-12: "there should be nothing that separates these default modules from any
module anyone else installs, basically at all"). A module in `modules/` here and one in anyone's folder go the same
way and must pass the same things. [docs/modules.md](docs/modules.md) is the guide; its first section gets one
running in ten minutes.

**The one path:**
1. `./jimos module new <name> [--kind KIND] [DIR]` writes a working, tested module of any type but tape, mixer and
   recorder (synth, drum, effect, input, note, modulator, clock, utility, synth-expression, drum-expression,
   master). Then change its id from `com.example.<name>`.
2. `./jimos module test DIR`: its own tests, on this computer.
3. Try it in the simulator: `./jimos module push DIR --target sim`, then `jimos ui`, `screenshot`, `record`.
4. `./jimos module build DIR`: the module file, and the automatic checks. These are the requirements, and they are
   the same for every module: the manifest against the descriptor, no floating point, only the export table, no
   hardware, the stack (docs/modules.md, "The rules").
5. `./jimos module push DIR --target device` (into RAM, gone at power-off) or `install` (into the storage's
   `modules/`: it loads now and at every start). The unit has one holder at a time ("Working in parallel").

On the unit, isolation is the safety net (ADR 0019): a module that faults or overruns its budget is stopped and named
on screen, and the rest plays on. A privileged module keeps SAFETY.md S10's rules: privilege is the one thing that
changes what a module must show.

**Tools any author may use, never requirements** (the owner, 2026-12-12). Each catches something; use the ones that
help:
- **A golden hash** of a rendered passage catches a change in the sound that nobody meant. It changes only on
  purpose: render and inspect the audio, then update the constant and say why in the commit message.
- **A block-size test** (the same sound in blocks of 1, 49 and 64 frames) catches state that depends on where a block
  ends. The scaffold writes one.
- **The Blackfin simulator** (`./jimos module test DIR --device`) catches what differs on the unit's processor: a
  64-bit multiply that became a library call, an alignment, a stack.
- **`./jimos module bench DIR`** says what the module costs as the unit runs it, every setting at each end, against
  isolation's budget (E404). The unit's meters decide (`jimos perf capture`). Nothing to write for it; no file in
  `bench/`.
- **A session** (`.jss`) drives its page in the simulator and compares the screen with a golden.

**The bundled set** (`JIM_BUNDLED_MODULES` in the root CMakeLists.txt) is only a list of the `.jmod` files the
firmware package carries and seeds on a first start. Being on it changes nothing a module must pass, and a module on
it can be removed like any other. No module is linked into the image (ADR 0018). The saved setup decides which module
fills a fixed place (the tape, the mixer, a channel's source); the list's order matters on the very first start only.

**A module kept in this repository** is laid out as any author's (docs/modules.md, "JimOS's own modules"):
`modules/<name>/` with `module.json` (ADR 0016: its id, kind, name and abi equal the descriptor's), its sources,
`include/jim/engines/<name>.h` exporting `extern const jim_module jim_engine_<name>;`, a `CMakeLists.txt` linking only
`jim_engine_api` and `jim_dsp` (and `jim_gfx`, `jim_ui` to draw), and its tests in `tests/`, added with
`jim_module_test`. Add the folder to the root `CMakeLists.txt`; add it to `JIM_BUNDLED_MODULES` only if the package
should carry it. A module has a type (its kind), capabilities and, for some types, plain manifest settings; there are
no flags (ADR 0020, section 3; docs/modules.md, "The manifest by type").

**Writing a good one.** Advice, not gates:
1. Without a `draw()`, your page is the UI kit's blocks (docs/plans/ui-kit.md, "Blocks"): give it a picture with
   `visual` and values in words with `show`. Help is built from your declared parameters, taps and `key_help` (what
   each key you take does); `help` lines are notes on anything else, never "blue: cutoff" or "T3: ..."
   (docs/plans/ui-kit.md). Name every control well: those names are the help.
2. Heavy work goes in L1, not in big memory (`bulk`: SDRAM on the unit): L1 is about ten times faster. The panel's
   video has priority on SDRAM (E103), so a burst there can no longer shift the picture, but it does wait behind the
   video and audio DMA. Heavy main-loop work (an FFT) goes in `config->idle_scratch` inside `idle()`: copy in, work
   there, copy out (E101).
3. Code off the audio path (drawing, help, menus) is `JIM_COLD`. On the unit every module's code, `process` included,
   runs from SDRAM through the instruction cache (E109, E144: the tape 10.7 % against 10.5 % from L1); L1 code is kept
   for the core's audio path. Memory is given by role, never by module name (ADR 0013, docs/memory.md): your state may
   be moved between `process()` calls, so it holds no pointers into itself. Don't contort a module to fit L1.
   A module with its own screen (`draw()`) follows [docs/drawing.md](docs/drawing.md): its style and its budget.
4. The unit's motion (the accelerometer, ADR 0009's M7 amendment): declare the capability `motion` and read
   `config->motion` (milli-g x, y, z; `readings` changes with each new value). Try it in the simulator with
   `tilt X Y Z`.
5. An instrument plays by its channel's expression (T2: the envelope, play mode, glide; the drum's dynamic
   envelope): declare the capability `expression`, keep a `jim_expression_reader`, and give the settings to
   `jim/dsp/voice.h` (`JIM_EXPRESSION_FOLLOW`) or `jim/dsp/drum_env.h` (`jim_drum_env_follow`) when it reports a change
   (docs/modules.md, "The services", `expression`). The settings are the core's state; never keep your own copy.
6. Use `core/dsp`'s operations; don't write them out again (E102). In `jim/dsp/fixed.h`: `q31_soft_clip` (the cubic
   clipper), `q31_crossfade` (a dry/wet mix) and `JIM_INLINE` for your own audio-path helpers. In `jim/dsp/svf.h`:
   `jim_svf_step` (a filter step returning band-pass and low-pass; `jim_svf_step_g` if you have g). A piece of DSP a
   second module needs moves to `core/dsp` with its semantics, tests and reference, then both call it.

## Working on the UI and the core

- **Drawing anything? Read [docs/drawing.md](docs/drawing.md) first** (the owner, 2026-12-07): the style the owner
  chose (line widths, colours, depth, motion) and what makes a screen fast on the unit (the 42 Hz panel's budget,
  segments, fills, the stack), with a checklist for a new screen.
- **Priorities: audio first, the screen a close second** (docs/architecture.md, principle 7). Audio must never be
  late; after that the screen gets whatever it needs to run steadily at the panel's full rate, 42 a second (L1, the
  main loop, the cache). Don't deprioritise drawing on principle: measure, and only give audio the win when the two
  really compete.

- **UI and UX decisions follow the OP-1's established conventions** (the owner, 2026-12-03): what a page shows,
  which key does what, how a list scrolls. Read the OP-1 guide v2.2 (`local/datasheets/`) first; the JimOS way
  only where the owner chose it (docs/plans/ui-kit.md).
- Build and check in the simulator first (ADR 0006): write or extend a
  session, run it, look at the screenshots. The core's sessions are in `tests/ui/` (`./jimos test`); a module's
  are in its folder, `modules/<name>/tests/ui/`, run among the test modules (`./jimos module test DIR`).
- **The core's tests use the core's test modules** (`tests/modules/`: small ones, a kind each, ids `test.<name>`;
  never bundled, never on a unit), never a real module (the owner, 2026-12-12): a core session starts with
  `boot seed tests` (or another of their sets, tests/modules/CMakeLists.txt), a core C test links `jim_test_<name>`.
  A real module's sound or page must be free to change without failing a core test. A session about one module is
  that module's own.
- New goldens: `./jimos test --update-goldens NAME` (a module's: `./jimos module test DIR --update-goldens`), then
  look at every changed PNG before committing; a golden is a claim that the screen is right.
- Draw with the UI kit (`jim/ui.h`) so what is drawn is recorded (`expect ui`).
- The core reaches hardware only through `jim/hal.h`; device code stays in
  `platform/op1`.

## Where things are

- Background research (stock firmware teardown, Opus, op1r, Hundekraft, the full
  report): `docs/research/`, git-ignored and present only on the original machine.
  It links into `local/` (also git-ignored): unpacked TE
  firmware in `local/firmware-analysis/`, third-party clones in `local/sources/`
  (op1emu, op1-sdk, Opus, op1r, Hundekraft...). Treat `local/sources/` as
  read-only reference; never copy TE code from anywhere.
- Experiments and measured results: `docs/experiments/README.md`. Log new ones there.
- Vendor manuals (git-ignored): `local/datasheets/`, as text in `local/datasheets/text/`; the index is
  `docs/hardware/references.md`.
- Current plan: `docs/plans/m1-synth-engine.md`.
