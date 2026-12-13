# Plan: every module equal, on a solid core

**Status:** done, 2026-12-12. Phases 0 to 3 are E406; 4 and 5 followed it. The done-when at the end holds; nothing
is left ("Where things stand").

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
- **The saved setup decides which module fills a fixed place.** ~~The list's order matters on the very first start
  only.~~ Replaced the same day:
- **One order for modules, everywhere.** "I don't like setting like an order for the modules, should just be
  alphanumeric and first one in the list loads if it's a fresh load. This rule should apply across the board for
  module types." Every list of modules of a kind is by the name it shows (letters without their case, a number in a
  name as a number, a tie by the id), and a place the setup names nothing for, or names a module that is gone for,
  takes its list's first. The order of `JIM_BUNDLED_MODULES`, of the payload and of the folder decides nothing.
- **A place the owner emptied stays empty.** A list's "none" (the clock's, the master module's) is kept in the
  setup and survives a restart; a place never filled is a fresh load.
- **Room for 128 modules.** "48 limit should be 128": `JIM_ISOLATED_MAX`, and every list holds what is installed.
- **Utilities are not second class:** a utility's page goes through the page code every module's page does.
- **No format history.** This is beta software: every file format's number is 1, another number is refused, nothing
  old is read. A sound file with a chunk the reader doesn't know is refused.
- **A recording is its WAV.** No second file beside it: the length and the name come from the WAV, and whatever else
  the recorder shows (the overview) is in the WAV or made from it.
- **The effects' goldens take a generated signal**, not another module's sound.
- **The core tests the core with test modules** kept with the tests: small, quick, never bundled.
- **One version:** `JIM_OS_VERSION`. A package is `JIMOS-<version>.OP1`; no second number in the build files.

## Where things stand (2026-12-12, all six phases done)

**On the unit, equal** (ADR 0018, `core/os/src/modules.c`): a bundled module is a `.jmod` file the package seeds into
`modules/` on a new version's first start, loaded exactly as an installed one; none of the repository's modules is
privileged; one you remove is never written back, one you replace never overwritten. One left untouched is updated
by a newer firmware's copy: an update channel, not a privilege. The core never names a module.

**In the repository, equal:**
1. **A module's tests are in its folder.** Its C tests in `modules/<name>/tests/`, its sessions in
   `modules/<name>/tests/ui/` with their goldens and their data. `./jimos module test DIR` and the ctest
   `ui_module_<name>` run the sessions; `./jimos test` runs the core's alone (`tests/ui/`).
2. **A module's tests need the SDK alone.** `jimos sdk check --all` copies every folder of `modules/` out beside a
   freshly exported SDK, builds it and runs its C tests and its sessions there: all 44 pass, in about half a minute.
   Every module has a test.
3. **A module's session runs among the test modules,** not the bundled set: the module under test is installed
   first, so it fills its kind's place, and `tests/modules/`' set fills the rest (docs/modules.md, "Sessions"). The
   SDK carries the test modules' simulator files and their sets. A change to one module's sound or page fails that
   module's tests and no other's: shown with gears' cutoff (its C test and its session, nothing else) and the tape's
   page (its session, nothing else).
4. **The core's tests use the test modules alone.** No core C test links a real module; no session in `tests/ui/`
   loads one. The simulator (`platform/sim/main.c`) names no module: an instrument is chosen by name or id, a file
   by its path.

**No session of a module loads another real module** (2026-12-12). The four that did (the sampler's and the drum
sampler's input sessions, the library's hand-over, the mixer's stereo session) run on three more test modules, each
in no set and loaded by the session that needs it: `test.take`, an instrument that takes a sample; `test.hand`, an
input that hands one over; `test.reel.pairs`, a tape whose tracks link in pairs. Each uses the public ABI and
services alone (the descriptor's big memory, `load` and `bulk_used`; the samples service and `jim_input_take`;
`jim_tracks_link`). `restore_quiet` (the core's restore with a sample that loads over many passes) is the core's
session, on `test.take`.

**No C test of a module loads another real module** (2026-12-12). The last that did was the mixer's
(`modules/mixer/tests/test_mixer.c` installed the real tape, recorded takes on it and played them through the mixer
and without it). What the case asks of a multitrack is tracks that sound and its own sum of them when no mixer mixes
them, not recording: it runs beside `test.reel.noise`, a fourth variant of the test tape (four tracks of noise while
the transport runs, the same from every start; with no mixer, their sum held at 16 bits over the live sound, as the
tracks service asks). The module host installs it by its id (`jim_host_install("test.reel.noise")`: an id that starts
`test.` is a test module's file). That the real tape's lent tracks sum to its own output is the tape's own test
(`test_tracks_sum_to_process`). Shown by writing the tape's lent tracks at half their level: of the 223 tests on the
host only `test_tape` fails; the mixer's old case fails on the same change.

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
- The setup records which module fills each fixed place; the first of a kind (by name, since the decision above)
  fills it only when the setup names none (or names one that is gone).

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
  Never bundled, never in the SDK's examples (the SDK carries their simulator files: phase 5's sessions run among
  them).
- `test_graph`, `test_sound_format`, `test_modfile` and the core's sessions move onto them; their goldens are made
  again, each PNG looked at.
- `scripts/check.sh --device` runs the core's Blackfin tests; a module's run only if its folder asks.

### 5. Every module's tests in its folder

- One module at a time: its C tests and its sessions into `modules/<name>/tests/` (`tests/ui/*.jss`, goldens beside
  them), built with the SDK alone.
- A module's session runs with the module under test and the test modules, not the bundled set; a session about one
  particular other module loads it and says why.
- `scripts/check.sh` checks a module here as any author's CI would: its manifest, its build, its own tests.

## Order

0 to 3 run side by side, each on its own branch, merged one at a time. Then 4, then 5: they change most of the
goldens and go one at a time.

**Done when:** no file outside `modules/<name>/` tests one module; no core test links a real module; a module copied
out of this repository builds and passes its tests with the SDK alone; and a utility's page is a page like any
other.
