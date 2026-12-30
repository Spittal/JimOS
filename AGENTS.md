# JimOS: guide for AI agents

JimOS is an open-source, from-scratch firmware for the original Teenage Engineering OP-1 (ADSP-BF524 Blackfin,
400 MHz, no FPU). README.md has the vision, docs/to-be-replaced/architecture.md the structure.

## The shape

- **The core** (`core/`): audio, the graph, storage, the UI kit, the module loader, the services. Freestanding C. It
  reaches hardware only through `jim/hal.h`.
- **Modules** (`modules/`, or anyone's folder): everything a musician touches: synths, drums, effects, the tape, the
  mixer, the utilities. Each is a `.jmod` file the core loads and runs isolated. Every module is equal: the ones
  here and one anyone installs go the same way and pass the same things. None is linked into the image.
- **The platform** (`platform/op1`): the drivers. `platform/sim` and `platform/host` run the same core on this
  computer.
- **Three places to run it:** the simulator (the whole OS, headless, on this computer: almost all work is done
  here), the Blackfin instruction simulator (the unit's processor, no drivers), and the unit.

## Safety, in short

Read [SAFETY.md](SAFETY.md) once; it is short. JimOS's shape keeps a unit safe: TE-BOOT, the boot loader, runs before
JimOS and can always install firmware, modules can't reach hardware, and the core reaches it only through the HAL. So
work on a module, the core or the UI in the simulator can't break a unit. What nobody does, ever:

1. Write OTP memory, or reference it in code.
2. Write TE-BOOT: NAND blocks 0 to 131, or its two files in the storage.
3. Create a tool that writes to a device or a `/Volumes/` path (the restart request and the developer commands to a
   running JimOS image are the exceptions, SAFETY.md S5).

And three things wait for the owner:

- **Installing** a package on the unit: only when the owner asks, in that session, with S5's copy procedure.
- **A guarded driver** (the NAND, I²C, the pins and panel, the clock: one file each, SAFETY.md's table): a chip write
  needs evidence; a power device's inferred value, a newly driven pin or a change to the panel's start-up needs the
  owner's approval.
- **Never commit** anything from `local/`, TE material, or a unit's personal data (device ids, OTP contents).

If a task seems to need anything else the rules cover, stop and ask.

## Which job is this?

| You are | Work in | Read | Your gate |
|---|---|---|---|
| Writing or changing a module | its folder | docs/to-be-replaced/modules.md | `./jimos module push DIR` while prototyping; `module test`, `module build` once settled |
| Changing the core | `core/`, `tests/` | docs/to-be-replaced/architecture.md | `./jimos check --device` |
| Drawing a screen, UI | the simulator | docs/to-be-replaced/ui-guidelines.md, docs/to-be-replaced/drawing.md | sessions and their goldens |
| Changing a driver | `platform/op1` | SAFETY.md, the chip's manual | the above, then the unit |
| At a milestone or a release | | docs/to-be-replaced/first-flash.md | `./jimos check --all` |

## The gates

There is no CI gate: these commands, run here, are the gates. (GitHub Actions only builds a release's SDK packages
and the Homebrew formula, `.github/workflows/release.yml`, ADR 0025.)

- **`./jimos check`, before every commit** (about 7 s warm). The core's checks, always: the safety scan,
  layering, generated tables, both builds, the core's C tests and sessions, every manifest, the export table, the
  L1 budget, the stack. Anything else only when what it reads changed since it last passed: a module's tests and
  sessions (its folder), the scaffold's tests, the SDK alone, the tools' self-tests.
- **`./jimos check --device`, when `core/` changed** (15 s with nothing to run, about 40 s after a core change).
  Also the core's tests and benchmarks in the Blackfin simulator, only the programs whose bytes changed. A change to
  a module alone doesn't need it.
- **`./jimos check --all`, at milestones and before a release** (about 3.5 minutes). Everything, changed or not:
  every module's tests, on the host and in the Blackfin simulator. A core change that breaks one module's test is
  found here, not at the commit: the core's own tests, on the test modules, are what must catch a core change.
- **`./jimos module build DIR`, for any module, anyone's.** The requirements, the same for every module: the
  manifest against the descriptor, no floating point, only the export table, no hardware, the stack.
- **On the unit, isolation is the safety net** (ADR 0019): a module that faults or overruns is stopped and named on
  screen; the rest plays on.

A check that fails stops you: read its exit status directly, and never chain a commit after it with `;`.

## Git

- In the main checkout, commit and push to `main` as you see fit: no branch, no worktree, no need to ask. Before a
  commit: `./jimos check` passes (`--device` too when `core/` changed) and the experiment log
  (docs/_further-reading/experiments/, one file an entry) is current.
- A change to SAFETY.md, `tools/check_safety.py` or `panel_sequence.def` goes in a dedicated
  commit that explains the change and its evidence. Allowlist and read entries may go with the code that needs them,
  each citing its source.
- Golden hashes and golden screens change only on purpose: render and listen, or look at every changed PNG, then
  update and say why in the commit message. A golden is a claim that the sound or the screen is right.
- The license is MIT. Original designs only: never copy TE code, never name another firmware or product in code, UI,
  logs or docs.

## Working in parallel

Only an agent working beside another takes a worktree (`./jimos worktree NAME`), removed with its branch once
merged. Read [docs/_further-reading/hardware_details/parallel.md](docs/_further-reading/hardware_details/parallel.md) first: lanes own files, and the module ABI is frozen.

- **The unit has one holder at a time.** Every `--target device` command takes or renews the claim and is refused
  while another agent holds it. `./jimos device status` shows who has it; release it when done. Without the unit,
  work in the simulator.
- **Nothing on the unit is kept until JimOS 1.0.0** (the owner, 2026-12-11): a tape, a recording, a setting or a
  preset may be made, changed or erased for a test without asking. SAFETY.md is untouched by this.

## Rules for code

- **Layers:** dsp ← engine ← engines ← platform (`tools/check_layers.py`). A module never includes another module,
  the tests' runner or a platform.
- **Portable code** (the core, modules) is freestanding C17: only `stdint.h`, `stddef.h`, `stdbool.h`, `limits.h`,
  `stdalign.h`. No heap, no floating point, no 64-bit multiplies in DSP paths (they become `__muldi3` calls).
- **Fixed point** goes through `jim/dsp/fixed.h`. A new operation needs exact semantics, edge-case tests and a sweep
  against a 64-bit reference (`tests/support/reference.h`). Use `core/dsp`'s operations; don't write them out again.
  DSP a second module needs moves to `core/dsp`, then both call it.
- **Everything a module touches is a service** (docs/to-be-replaced/architecture.md, principle 8; ADR 0020; the owner: "this is the
  whole architecture"). What a module needs from the OS or the hardware comes through a service in its config,
  declared as a capability in its `module.json`. Never add a field, an action, a flag or an export for one module's
  need; never name a module in the core; if a module here needs what no service gives, build the service.
- **Shared state is read, not written** (principle 6): a module reads the core's state and asks for changes; the
  core decides. Never give one kind of module a private pointer into the core.
- **The core's tests use the core's test modules** (`tests/modules/`, ids `test.<name>`), never a real module: a
  real module's sound or page must be free to change without failing a core test. A session about one module is
  that module's own, in its folder.
- **Performance claims** need a measured number, and say which kind. A module's cost: the unit's meters decide
  (`./jimos perf capture`); `./jimos module bench DIR` is the quick look. The core's: the benchmarks in `bench/`
  (`./jimos perf sim --only core`, `perf diff`). Simulator cycles have no cache or SDRAM model: measure new assembly
  on the unit. `bench/` holds the core's benchmarks only.
- **Read the manual before touching a chip or a core feature** (registers, interrupts, caches, DMA): cite the
  chapter and page in the comment and the experiment entry. The PDFs are in `local/datasheets/`, as text in
  `local/datasheets/text/`. The manual predicts, the unit confirms.
- **Generated files** (`core/dsp/src/tables.c`): edit `tools/gen_tables.py`, rerun it.
- **Names:** `jim_` prefix, `snake_case`, public headers under `include/jim/...`, private headers beside the sources.

## Writing a module

[docs/to-be-replaced/modules.md](docs/to-be-replaced/modules.md) is the guide; its first section gets one running in ten minutes.

**Prototype first, test later** (the owner, 2026-12-12: "this type of rapid development is rad"). While a module's
sound or page is being found, the loop is edit, push, look and listen, nothing else: no tests, goldens, hashes or
measurements per change, and no commits until the work settles. A push takes about a second:

```sh
./jimos module push DIR --target device             # into the unit's RAM, replacing the running one (no tests run)
./jimos module push DIR --target sim                # or the simulator; then ./jimos screenshot, ui, record
```

Let the owner hear and see each change on the unit, and go by what they say. Tests and goldens go stale while
prototyping; that is expected. When the owner says it is settled, wrap up: update the sound hashes and goldens (look
at and listen to each), its sessions, the core's tests for any new `core/dsp` operation, then the gates and one
commit. The path, for a module here or anywhere:

1. `./jimos module new <name> [--kind KIND] [DIR]`: a working, tested module (any type but multitrack, mixer, recorder).
2. `./jimos module push DIR --target sim` or `--target device`, change it, push again: the loop above.
3. Once it settles: `./jimos module test DIR` (its own tests and sessions) and `./jimos module build DIR` (the module
   file, and the requirements).
4. `./jimos module install DIR --target device`: into the storage's `modules/`.

Tools any author may use, never requirements (the owner, 2026-12-12): a golden hash of a rendered passage, a
block-size test, the Blackfin simulator (`./jimos module test DIR --device`), `./jimos module bench DIR`, a session
(`.jss`) against a golden screen. docs/to-be-replaced/modules.md says what each catches.

A module kept here is laid out as any author's: `modules/<name>/` with `module.json`, its sources, its
`CMakeLists.txt` and its tests in `tests/` (added with `jim_module_test`). `JIM_BUNDLED_MODULES` in the root
CMakeLists.txt is only the list of `.jmod` files the package carries; being on it changes nothing a module must
pass, and its order never matters (the owner, 2026-12-12). The saved setup decides which module fills a fixed place
(the tape, the mixer, a channel's source); a place it names nothing for takes the first of its list, and every list
of modules is by the name it shows (`./jimos module list` prints that order).

Good to know before you write one (docs/to-be-replaced/modules.md has the rest):

- Without a `draw()`, the page is the UI kit's blocks; help is built from your declared parameters and `key_help`,
  so name every control well. With a `draw()`, follow docs/to-be-replaced/drawing.md.
- Your state may be moved between `process()` calls: it holds no pointers into itself. Code off the audio path is
  `JIM_COLD`. Heavy main-loop work goes in `idle()`, in `config->idle_scratch`.
- An instrument plays by its channel's expression: declare the capability `expression` and follow it
  (`jim/dsp/voice.h`, `jim/dsp/drum_env.h`); never keep your own copy of the settings.

## Working on the UI and the core

- **Audio first, the screen a close second** (principle 7): audio is never late; after that the screen gets what it
  needs to run steadily at the panel's 42 a second. Measure before giving either the win.
- **UI decisions follow the OP-1's established conventions** (the owner, 2026-12-03): read the OP-1 guide
  (`local/datasheets/`) first; the JimOS way only where the owner chose it (issue #30).
- **Build and check in the simulator first:** write or extend a session, run it, look at the screenshots. The core's
  sessions are in `tests/ui/` and start with `boot seed tests`; `./jimos test --update-goldens NAME` makes a golden
  (a module's: `./jimos module test DIR --update-goldens`). Draw with the UI kit (`jim/ui.h`) so what is drawn is
  recorded (`expect ui`).

## Commands

`./jimos --help` lists every one. The daily ones:

```sh
./jimos check [--device | --all]                    # the gates (above)
./jimos test [NAME...]                              # the core's sessions (tests/ui/*.jss), against goldens
./jimos module list | info DIR | test DIR | build DIR | bench DIR | new NAME
./jimos ui --do "press drum; turn enc1 5"           # what is on screen, as JSON
./jimos screenshot out.png --do "down help"         # the screen as a PNG: look at it
./jimos sim --record out.mp4 --do "down c4; wait 1s; up c4"   # a video with the sound, the unit drawn
./jimos sim --watch                                 # the simulator in real time in a window, for a person (SDL2)
./jimos sdk check --all                             # every module built and tested with the SDK alone (~30 s)
./jimos perf sim --only core                        # the core's cycle benchmark; perf diff A B
python3 -I tools/audio_stats.py out.wav             # levels, clipping, DC, stereo, brightness
```

With the unit (set `JIMOS_AGENT`; one holder at a time):

```sh
./jimos device status                               # who holds the unit; claim, release
./jimos run build/bfin-sim/platform/op1/jimos-os.ldr    # build, safety check, package check, run from RAM
./jimos log --target device --for 20                # the unit's log (--once: what's there now)
./jimos do "down c4; wait 500; up c4"               # input events over USB
./jimos watch [--record out.mp4 --for 10]           # the unit live in a window (SDL2), played from it; or a video
./jimos screenshot out.png --target device          # what the unit shows
./jimos crash --target device                       # the last crash, decoded
./jimos perf capture run.json                       # the unit's meters as a run
./jimos ls PATH | pull | push | rm | backup | restore   # the unit's files
```

## Where things are

- Further reading (docs/_further-reading/): written by AI agents, kept for reference, not shown on the docs site.
  - Experiments and measured results: its `experiments/`, one file an entry (`E276.md`). Log new ones there, numbered.
- **Project tracking is GitHub's** (the owner, 2026-12-18): the roadmap is the milestones, the work is issues, labelled by
  area (`area: core`, `area: hardware`...); `needs decision` waits on the owner. `gh issue list -m "1.0.0"`,
  `gh issue list -l "area: hardware"`. No plan files in the repo: a plan is an issue's body or comments. File an
  issue for work that outlasts a session or someone else might take; close it from the commit (`Fixes #NN`). The
  old plans and the roadmap are closed issues, each linking its text as it last stood.
- Decisions: GitHub issues labelled `decision` (`gh issue list -l decision -s all`), titled `ADR NNNN: ...`;
  ADR NNNN is issue #NNNN, so a new decision's title takes its issue's number.
- Memory by role: docs/_further-reading/hardware_details/memory.md. Hardware notes: docs/hardware.mdx.
- `local/` and `docs/research/` are git-ignored and only on the original machine: vendor manuals, unpacked TE
  firmware, third-party clones (`local/sources/`, read-only reference).
