# A module's folder

Every module is one folder under `modules/`, laid out as a module developer's would be
(the owner, 2026-12-08: "a folder per module... packaged up and tested like we expect module developers to do it").
The contract it implements is the module ABI ([ADR 0007](adr/0007-one-module-abi.md), `core/engine/include/jim/module.h`,
until JimOS 1.0.0 always ABI 1, and a module is built for the JimOS it runs on); its manifest is [ADR 0016](adr/0016-module-manifest.md)'s.

```
modules/<dir>/
  module.json                 the manifest: id, version, kind, abi, name, description, license, authors (ADR 0016)
  CMakeLists.txt              its library, jim_engine_<dir>, and its tests (jim_module_test)
  include/jim/engines/<dir>.h its public header: extern const jim_module jim_engine_<dir>;
  <dir>.c, screen.c, ...      its sources; private headers beside them
  tests/test_<name>.c         its tests: golden hashes, block-size invariance, whatever it promises
```

`<dir>` is a C identifier (`input_mic`); the id is the module's name forever (`org.jimos.input.mic`, ADR 0016 section
3) and needn't match it.

## module.json

```json
{
  "schema": 1,
  "id": "org.jimos.gears",
  "version": "1.0.0",
  "kind": "synth",
  "abi": 1,
  "name": "gears",
  "description": "A subtractive synth with a backlash distortion, eight voices, stereo.",
  "license": "MIT",
  "authors": ["JimOS contributors"]
}
```

- `id`, `kind`, `name` and `abi` are also in the descriptor; they must be equal, and the build checks it (below). The
  descriptor stays what the unit runs.
- `version` is semver, with ADR 0016's rules: *major* when a saved sound may sound different or a control moved,
  *minor* when something was added that leaves every saved sound as it was, *patch* for a fix that changes neither.
  The default set's modules started at 1.0.0; the prototypes (belt, toad, collage, fabric) at 0.1.0.
- `description`: one line, at most 160 characters. `name`: at most 12 (`JIM_NAME_MAX`).
- Optional: `bulk_min`, the least big memory it can work with (ADR 0013, 4; at most its `bulk_size`; absent: all or
  nothing); `cpu`, once the measuring tool exists (ADR 0016 section 4); `"privileged": true`, to ask for privileges
  (below: only the owner grants them).
- Never in it: what the build knows better (state size, `bulk_size`, flags, `state_version`, the stack, the imports).
  `jimos module info` shows them, computed.

## Tests

A module's own tests live in its `tests/` folder and are added in its `CMakeLists.txt`:

```cmake
jim_module_test(test_engine_gears tests/test_engine_gears.c LIBS jim_engine_gears jim_gfx jim_runtime jim_scenarios SHARDS_BFIN 3)
```

(`cmake/jim_module.cmake`.) Each builds natively on the host and for the Blackfin, where it runs in the instruction
simulator; `SHARDS_BFIN K` splits a long one over K programs there (tests/CMakeLists.txt, "Shards"). They include
`support/test.h` (`tests/support/`, shared: the runner, the golden hash, the 64-bit references) and carry the label
`module:<dir>`. `ctest --preset host` runs them with every other test.

An audio module has at least a golden hash and a block-size invariance test (AGENTS.md, "Adding an engine"). A test
of several modules together, or of the core with modules, stays in `tests/` and is labelled with each module it covers
(`JIM_TEST_MODULE_LABELS` there: the four inputs' `test_inputs`). A module's screens are tested by the simulator's
sessions in `tests/ui/` (`./jimos test`).

## Checking and building one

```sh
./jimos module list                      # every module: id, version, kind, ABI, in the default set (--json)
./jimos module info gears                # its manifest and computed fields (a folder, a folder name or an id; --json)
./jimos module test modules/gears        # exactly its tests on the host (--device: in the Blackfin simulator too)
./jimos module check modules/gears       # module.json against the descriptor, its layering, its tests (--device)
./jimos module build modules/gears       # its library for both targets, check, the stack, then the module file
```

`build` writes `build/modules/<id>-<version>.manifest.json` (the checked manifest and the computed fields) and
`.descriptor.json`, then calls `tools/mkjmod.py` for the `.jmod` (M4.5, the loader's) when it exists.

`scripts/check.sh` checks every folder's `module.json` against its compiled descriptor
(`tools/check_modules.py`, over `jimos-module-info`, a host program linking every module: `tools/module_info/`) and
fails on a missing or invalid manifest, a difference, or a folder without a descriptor.

## Where it runs: a file in the modules folder

No module is linked into the image ([ADR 0018](adr/0018-module-files.md)). A module is installed when its `.jmod`
is in the storage's `modules/` folder: the unit reads the folder at every start and after disk mode's eject.

```sh
./jimos module install modules/gears --target device   # into modules/ with the storage's own commands: loads now
./jimos module remove org.jimos.gears --target device  # out of the folder: unloads now
./jimos module push modules/gears --target device      # into RAM only, for developing and previewing: gone at power-off
```

The default set (`JIM_DEFAULT_MODULES` in the root CMakeLists.txt) ships in the firmware package as a payload and is
seeded into the folder on the first start of each new set. A module the owner removed is never written back, and one
the owner replaced is kept (ADR 0018, section 5). `jimos-os-empty` is the image with no payload: it starts with no
modules, saying so. In the simulator, the modules are host libraries in the same `.jmod` wrapping, seeded the same
way (`jimos-sim --seed none` starts it empty).

## Isolated or privileged

A module file runs **isolated** unless the owner granted it **privileges** ([ADR 0019](adr/0019-module-isolation.md),
SAFETY.md S10). Isolated, each callback runs in the processor's user mode: it writes only its own memory (its states
and bulk, from the isolation arena, and what the call hands it), reaches no hardware, and has a time budget; one that
faults or overruns is stopped and unloaded, named on screen, and the rest plays on. It draws through gates (the core
draws for it once the arguments are checked: `core/os/isolated.def`), and its `post()` requests are taken after the
call. On the unit an isolated call costs about 700-1000 cycles to get in and out; chef, isolated or privileged, costs
the same per mille (E224). Privileged, a module runs exactly as JimOS's own code: direct calls, memory by role.

- Your manifest may ask: `"privileged": true`. That's a request; the owner decides.
- The owner grants: `./jimos module install FILE --privileged`, `./jimos module grant ID`, or a yes on the unit the
  first time a module asking for them loads (orange: grant them; blue, any other key, or no answer: isolated).
  `./jimos module revoke ID` takes them back. A grant is bound to the file's CRC-32: a new build of the module runs
  isolated until it is granted again. The grants are the storage's `system/privileged`.
- JimOS's default set ships granted (the seeder grants each file it writes).
- An isolated module can't (yet) be a tape, a mixer, a recorder or a utility, have the tracks, album or live-load
  flags, or call the exports `isolated.def` denies (the UI kit's page builders, `jim_list_play`): the loader refuses
  it, saying it needs privileges and which call.
- Isolated, your module's globals are read-only (they always were by the ABI: modules own no memory), and
  `config->idle_scratch`, `audio_scratch` and `samples` are null: use your state and bulk.
- `./jimos module list --target device` says which runs how; `./jimos module info X.jmod --target device` whether a
  file asks and whether the unit granted it.

## Adding one

1. `modules/<dir>/` as above; add `add_subdirectory(modules/<dir>)` to the root `CMakeLists.txt`, and its folder name
   to `JIM_DEFAULT_MODULES` there if it ships in the default set.
2. Its library links only `jim_engine_api`, `jim_dsp` and, to draw, `jim_gfx` and `jim_ui` (`tools/check_layers.py`).
3. `module.json`, then `./jimos module check modules/<dir>`.
4. A benchmark entry in `bench/` for an audio module.

The rest of what a module must do (memory by role, `JIM_COLD`, drawing, help, motion) is AGENTS.md's "Adding an
engine".
