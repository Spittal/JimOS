# Plan: every module equal, on a solid core

**Status:** in progress, 2026-12-12. Phases 0 to 3 started; 4 and 5 follow them.

The owner, 2026-12-12: *there should be nothing that separates these default modules from any module anyone else
installs, basically at all.* JimOS's own modules are modules like anyone's. The firmware package installs a set of
them on the first start, and each one can be removed like any other. Prototyping a module is fast, and nothing about
where a module lives (this repository or anywhere else) changes what it must pass. The core is small, tested by
itself, and names no module.

## Decisions (the owner, 2026-12-12)

- **Three tiers:** the host simulator, the Blackfin simulator, the unit (ADR 0021). Everything works from a clone.
- **One path for every module:** `module new`, `module test` (host), try it in the simulator, `module build` (its
  automatic checks), `push` or `install`. Golden hashes, the Blackfin simulator (`module test --device`) and
  `module bench` are tools any author may use, never requirements. Isolation on the unit is the safety net (ADR
  0019). A privileged module keeps SAFETY.md S10's rules: privilege is the one thing that changes what a module must
  show.
- **A module's tests are in its folder**, the C tests and the sessions both, built with the SDK alone.
- **`bench/` is the core's.** A module's cost is `jimos module bench`; the unit's meters decide (E404).
- **The bundled set is a list** of the `.jmod` files the package carries. A removed module is never written back;
  removing the only tape is allowed, and its place stays empty.
- **The saved setup decides which module fills a fixed place.** The list's order matters on the very first start
  only.
- **Utilities are not second class:** a utility's page goes through the page code every module's page does.
- **No format history.** This is beta software: every file format's number is 1, another number is refused, nothing
  old is read. A sound file with a chunk the reader doesn't know is refused.
- **A recording is its WAV.** No second file beside it: the length and the name come from the WAV, and whatever else
  the recorder shows (the overview) is in the WAV or made from it.
- **The effects' goldens take a generated signal**, not another module's sound.
- **The core tests the core with test modules** kept with the tests: small, quick, never bundled.
- **One version:** `JIM_OS_VERSION`. A package is `JIMOS-<version>.OP1`; no second number in the build files.

## Where things stand (after E405)

**On the unit, already equal** (ADR 0018, `core/os/src/modules.c`): a bundled module is a `.jmod` file the package
seeds into `modules/` on a new version's first start, loaded exactly as an installed one; none of the repository's
modules is privileged; one you remove is never written back, one you replace never overwritten. One left untouched
is updated by a newer firmware's copy: an update channel, not a privilege. The core never names a module.

**In the repository, not equal:**
1. **The rules.** AGENTS.md's "Adding an engine" asks a golden hash and a block-size test of a module here.
2. **Module tests outside their folder:** `tests/test_time_screens.c` (metronome, endless, arp), `test_drum_env.c`
   (drumsampler, drumsynth), `test_inputs.c` (the four inputs); and all 90 sessions are in `tests/ui/`.
3. **Module tests reaching past the SDK:** eleven effects' tests link gears for their input; arp, endless,
   metronome, twin, tape and mixer link the core (`jim_os`); mixer links tape.
4. **Core tests leaning on real modules:** `test_graph.c` (eq, drive), `test_sound_format.c` (gears, bricks,
   drumsynth), `test_modfile.c` (chef), `test_relocate.c` (every module), and nearly every session.
5. **The bundled list** (`JIM_DEFAULT_MODULES`) is also the order the core finds modules in.
6. **In the core:** utilities have their own page host in `os.c`; the album keeps a state file beside the WAV.

## The phases

### 0. The foundation, before anything moves

- Every format number back to 1 (the `.jmod` header, sound files, `live/setup`, each module's saved state).
- The album reads a recording from its WAV alone; `recording.state` goes.
- The utility host shares the page code: a utility is a page target like any module's (values, help built from its
  declared controls, `expect ui` records). The stack's margin (420 bytes free against 400, E324) is kept.
- One version: `JIM_OS_VERSION`; `docs/first-flash.md` and the root `CMakeLists.txt` say nothing else.

### 1. The rules and the list

- AGENTS.md: "Adding an engine" becomes "Writing a module": the one path. The guidance on audio-path code (L1,
  `JIM_COLD`, `core/dsp`) stays, as advice.
- docs/modules.md: "Testing" says what each tool is for, not which are required.
- `JIM_DEFAULT_MODULES` becomes `JIM_BUNDLED_MODULES`; nothing reads it as a status.
- The setup records which module fills each fixed place; the first found of a kind fills it only when the setup
  names none (or names one that is gone).

### 2. The SDK carries what a module's tests need

- The SDK export gains the test support the modules' tests build on: the runner, the shared checks, the generated
  signal, and a small module host for a test that needs the core around its module (so no module's test links
  `jim_os`).
- `jimos module test DIR` runs the sessions in `DIR/tests/ui/` too, with their goldens beside them.
- `test_relocate`'s check becomes one `module build` makes of any module.

### 3. The effects' goldens on a generated signal

- One fixed signal in the test support (integer arithmetic, the same on every machine). Each effect's test renders
  it; no effect's test links another module. About ten hashes change; each is rendered before and after and listened
  to before its constant is accepted.

### 4. The core tests the core

- `tests/modules/`: a few test modules, one for each kind the core's tests need, each as small as its test allows.
  Never bundled, never in the SDK's examples.
- `test_graph`, `test_sound_format`, `test_modfile` and the core's sessions move onto them; their goldens are made
  again, each PNG looked at.
- `scripts/check.sh --device` runs the core's Blackfin tests; a module's run only if its folder asks.

### 5. Every module's tests in its folder

- One module at a time: its C tests and its sessions into `modules/<name>/tests/` (`tests/ui/*.jss`, goldens beside
  them), built with the SDK alone.
- `scripts/check.sh` checks a module here as any author's CI would: its manifest, its build, its own tests.

## Order

0 to 3 run side by side, each on its own branch, merged one at a time. Then 4, then 5: they change most of the
goldens and go one at a time.

**Done when:** no file outside `modules/<name>/` tests one module; no core test links a real module; a module copied
out of this repository builds and passes its tests with the SDK alone; and a utility's page is a page like any
other.
