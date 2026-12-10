# ADR 0016: The module manifest, versions and a package manager

**Status:** accepted 2026-12-08 (the owner: a JSON manifest, as package managers have, and "some package manager
features like versioning"; "a very rudimentary package manager as part of the CLI"; accepted: "You can change ADR 16
to accepted"). **Landed (E214, 2026-12-08):** section 1's `module.json` in every module folder, checked against the
compiled descriptors by `scripts/check.sh`; each module's tests in its folder; section 5's `jimos module list`, `info`,
`test`, `check` and `build` up to the `.jmod` (its header and the loader's verbs are M4.5's) ([modules.md](../modules.md)).

## Context

A module is described by its C descriptor (`jim_module`, `core/engine/include/jim/module.h`), compiled with its code
into the image. That descriptor is what the core runs, and it stays so. What it doesn't hold, or holds only once the
code is compiled:

- the module's own version (it has `abi_version` and `state_version`, not a release number);
- who made it, under which licence, what it is for;
- what it costs: CPU and stack;
- what it needs from the core, by name.

M4.5 (`docs/plans/m4-modules.md`) plans the module file, the `.jmod`: relocatable, imports by name from the core's
API, a CRC and "a manifest (id, type, ABI version, name, the controls it uses, help text)". Its format isn't designed
yet. Once people copy module files onto a unit, JimOS needs what package managers give: which version is installed,
whether it will run on this OS, whether a newer one replaces it, and whether a saved sound still means the same thing.

Open-XY's machine SDK for the OP-XY (read 2026-12-08, for ideas only; ADR 0005) describes each machine with
`definition.json` and `machine.json`, checks declared sizes against the compiled types, and learned that saving a
machine's number rather than its name breaks projects when firmware is rebuilt (its "companion" files repair that).

## Decision

### 1. A `module.json` in every module's folder

Written by the module's author, beside its sources (`modules/<name>/module.json`). For people and tools: the unit
never parses JSON (portable code is freestanding C with no heap).

| Field | Written by | Meaning |
|---|---|---|
| `schema` | author | 1 |
| `id` | author | reverse-DNS, as the descriptor's `id`; stable forever |
| `version` | author | the module's release, semver (`1.2.0`); rules in 3 |
| `kind` | author | the module's type (ADR 0020 section 3): `synth`, `drum`, `effect`, `input`, `note`, `modulator`, `tape`, `mixer`, `recorder`, `clock`, `utility`, `synth-play-style`, `drum-play-style`. Some types have settings of their own (an effect's `"master-bus"` and `"effect-list"`): docs/modules.md, "The manifest by type"; a key that isn't its type's is refused |
| `abi` | author | the module ABI it is built for, `JIM_MODULE_ABI_VERSION` |
| `name` | author | as shown on screen, at most `JIM_NAME_MAX` characters |
| `description` | author | one line, at most 160 characters |
| `license` | author | an SPDX identifier (`MIT`) |
| `authors` | author | names, optionally with a URL |
| `cpu` | measured | see 4; optional until the measuring tool exists |
| `privileged` | author | `true`: the module runs privileged, as JimOS's own code does, outside isolation ([ADR 0019](0019-module-isolation.md)); absent: it runs isolated. Highly advised against unless its kind can't run isolated; `jimos module check` warns when it could. Amendments of 2026-12-08 and 2026-12-09 (no owner's grant, E276) |
| `privileged_reason` | author | Optional: a sentence saying why it needs privileges, shown by `jimos module install` and `info` |
| `bulk_min` | author | the least big memory it can work with, in bytes (a tape: a shorter tape), at most `bulk_size`; absent: `bulk_size`, all or nothing. Amendment of 2026-12-08, with ADR 0013's |

The build checks every field the descriptor also holds (`id`, `kind`, `name`, `abi`) against the compiled descriptor
and fails on a difference: the descriptor stays the one truth the unit runs, and the JSON can't drift from it.

Never written by hand, because the build knows them better: state size and alignment, `bulk_size`, flags,
`state_version` (all from the descriptor), the stack each callback needs (the stack plan,
[audio-stack.md](../plans/audio-stack.md)), and the core functions the module imports (from its object's undefined
symbols). The build adds them to what it writes into the `.jmod`.

### 2. In the `.jmod`: a binary header, not JSON

The build turns the checked `module.json` and the computed fields into a fixed-layout header at the start of the
`.jmod`: a magic word, the header's version, the numbers above, offsets to the strings, the import list and the CRC
over the file. The loader reads it without parsing anything and refuses, with a reason in the log and on screen, a
file whose CRC, ABI, kind or folder doesn't match (`m4-modules.md`, "The `modules` folder": refuse, never guess). The
byte layout is designed with M4.5, not here.

### 3. Versions

- **The module's `version`**, semver:
  - *major*: a saved sound may sound different, or a parameter was removed or moved;
  - *minor*: something added that leaves every saved sound as it was (a new parameter whose zero or default plays
    as before);
  - *patch*: a fix that changes no saved data and no control.
- **`state_version`** (the descriptor's) goes up whenever what `save()` writes changes; `load()` is told the version
  it reads and either reads it or refuses (ABI 6). A major version is the usual time for it, not the only one.
- **`abi`** must equal the core's `JIM_MODULE_ABI_VERSION`, as `module.h` already requires. Until JimOS 1.0.0 it is
  1 (the owner, 2026-12-09: "no need for versioning yet. When we hit 1.0.0 we'll start versioning the ABI"), and the
  contract may change under it: a module is built for the JimOS it runs on, and anything else is refused with the
  reason (ADR 0007, "the ABI back to 1"). A range of ABIs is a later decision, if the ABI ever grows by compatible
  amendments only.
- **Ids are names, forever.** An id is never reused or renamed. Whatever JimOS saves (sounds, presets, projects,
  settings) names a module by its id, never by a number or a position in a list. (Open-XY's lesson; the follow-up
  checks our saved formats against this rule.)
- **Modules depend only on the core.** No module needs another module (engines never include other engines), so
  there is no dependency solving: a module runs if the core's ABI matches and every import it lists exists.

### 4. CPU cost: declared, and timed live

- `cpu` in `module.json`: an `average` and a `worst` block, in cycles per 64 frames, measured on the unit with every
  control swept through its range (one at a time, then all at their heaviest), plus the image and date it was
  measured on. The worst block matters more than the average: one late block is one click.
- The OS uses the declared figures **before** loading: the budget a set of modules would take, a warning or a refusal
  when it won't fit.
- The unit times every `process()` call with the cycle counter while it runs (M4.4's per-module meters). That timing
  is the truth while playing, and what the isolation plan (M4.6: a module that overruns is unloaded and named) acts
  on. A declared figure is the author's word; the live timing can't be talked past.
- Built-in modules carry the field too, measured the same way, so the budget covers them.

### 5. A rudimentary package manager: `jimos module`

Verbs of the existing CLI (`tools/jimos.py`), each working on the simulator and the unit like its other verbs:

| Command | Does |
|---|---|
| `jimos module build DIR` | Builds the module into `build/modules/<id>-<version>.jmod`: checks `module.json` against the descriptor, runs the stack and assembly checks ([audio-stack.md](../plans/audio-stack.md), [assembly-rules.md](../plans/assembly-rules.md)), writes the header |
| `jimos module info FILE\|ID` | The manifest and computed fields, as text or `--json` |
| `jimos module list [--target sim\|device]` | What is installed: id, version, kind, ABI, built in or a file, loaded or refused (and why) |
| `jimos module install FILE [--target ...] [--force]` | Copies the file to `modules/<id>.jmod` (one folder, ADR 0018). Refuses another ABI, a kind that doesn't match, or a version lower than the installed one (unless `--force`). Before replacing a file it pulls the old one into `build/modules/backup/` |
| `jimos module remove ID [--target ...]` | Removes the file. A built-in module can't be removed |

- **On the unit, nothing new is needed.** Install, list and remove use the file commands that exist (`jimos ls`,
  `pull`, `push`, `rm`; SAFETY.md S5's developer commands, requests 9–12): a file written through the storage's own
  calls, atomically, CRC-checked. No new USB request and no change to SAFETY.md.
- **Agents** install on the unit only when the owner asks (AGENTS.md: copy a package or plugin to the unit's disk only
  when the owner asks), and take the unit's claim first (`docs/parallel.md`). The simulator has no such limit.
- `jimos push x.jmod` stays what M4.5 plans: the developer's loop, into RAM, gone at power-off. `install` is the
  persistent copy.

**Not in this first version:** a registry or download from the internet; signatures; dependency resolution (none is
needed, 3); upgrading several modules at once; a lock file. A later catalog could be an index of module repositories
pinned by commit, as Open-XY's is.

## Consequences

- Every module folder gets a `module.json`, the built-in ones included, so `jimos module list` and the stack utility
  can show every module the same way. `scripts/check.sh` checks them against the descriptors.
- The descriptor in C stays what the unit runs; JSON is a build input and a tool's output only.
- The `.jmod` header, `install` to a unit and the live loader's checks wait for M4.5 (module files) and M4.6
  (isolation). Before then, `module.json`, its check, `info` and `list` over the built-in modules can land.
- The `cpu` field waits for a measuring tool (a sweep of every control on the unit), which is its own step.
- The rules in 3 are a commitment to whoever saves a sound: breaking one needs a major version.
