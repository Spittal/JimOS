# ADR 0020: Capabilities and services for modules

**Status:** proposed 2026-12-09, for the owner's review. The owner asked for "a super expressive, flexible, and safe
bunch of APIs for the modules to hook into", after a review of the module system found parts designed when every
module was compiled into the image.

## Context

Every module is a file now (ADR 0018). Isolation is the default and privileges are granted by the owner (ADR 0019,
SAFETY.md S10). The review of 2026-12-09 found four kinds of leftovers. Two are being fixed without a decision: the
UI kit and memory for isolated modules (ADR 0019's follow-up), and building a module outside this repository (the
SDK). The ABI also resets to 1 until JimOS 1.0.0 (the owner: "no need for versioning yet"). This ADR covers the rest:

1. **Privilege is all or nothing.** A module that only needs to be the mixer (to read the tracks) must be given the
   whole machine: supervisor mode, every register.
2. **Hardware features become global ABI changes.** The FM radio added `JIM_ACTION_RADIO_TUNE`,
   `JIM_ACTION_RADIO_SEEK` and `jim_state.radio`, which every module sees. The sample library did it better: a small
   service (`config->samples`) handed to the modules that use it.
3. **Flags that describe our own modules, not abilities:**
   - `JIM_FLAG_EQ`: "the mixer key's T2 shows the first with it";
   - `JIM_FLAG_INPUT_JACK`: "the input module hearing the line jack";
   - `JIM_FLAG_DRUM_ENV`: "the host keeps the drum channel's envelope bank".

   A third-party author can't tell from them what they mean for their module.
4. **Missing services:**
   - no log, so a module can't say anything on the unit;
   - no files of its own (user presets, wavetables), only a save/load blob and the read-only sample library;
   - no MIDI.
5. **Fixed shapes with workarounds:** eight control slots with 12-character names; a module that uses fewer names the
   rest `"-"` to hide them.

## Decision

### 1. Capabilities instead of one privileged switch

A module lists in `module.json` the capabilities it needs (`"capabilities": ["tracks", "storage"]`). The loader gives
it only those, and refuses at load any use of a service it didn't ask for (the service's pointer is null in its
config). Three tiers:

| Tier | Capabilities | Granted |
|---|---|---|
| **Open** | `samples` (read the sample library), `motion`, `input` (hear the platform's input), `transport` (post tempo, start, stop), `route` (choose the platform's input), `radio`, `log` | always: shown by `jimos module info` and on the unit's module list |
| **Asked** | `storage` (its own folder, below), `midi`, `tracks` (read the multitrack: a mixer), `album` (a recorder's ring) | the owner grants each, as privileges are granted now (`install --grant storage`, a yes on the unit), bound to the file's CRC |
| **Privileged** | everything, in supervisor mode | the owner, as today (S10); for JimOS's own default set and for drivers |

The core mediates every Open and Asked capability (requests, services), so none reaches hardware: S10 holds for any
module that isn't privileged. A tape, a mixer or a recorder can then run isolated once their capabilities are
services, which is the point of `tracks` and `album`; until then they stay privileged-only (ADR 0019).

### 2. Hardware and system features as services, not global state

Each feature a module may use is a small table of functions in its config, given only to a module with the
capability, as `jim_samples` is:

- `config->radio`: tune, seek and status. `JIM_ACTION_RADIO_TUNE`, `JIM_ACTION_RADIO_SEEK` and `jim_state.radio` leave
  the ABI.
- `config->midi`: send, and notes and controllers received; MIDI in for notes stays the core's.
- `config->storage`: read, write, list and remove inside `data/<module id>/` on the drive, through the storage's own
  calls (S3). Nothing outside that folder; files written atomically, as the developer commands write them.
- `config->log`: one line, at a level, into the unit's log, prefixed with the module's id and rate-limited so a module
  can't flood it.
- `config->motion` stays as it is: already a read-only pointer given by flag; its flag becomes the capability.

A future feature (Bluetooth, a new sensor) adds a service and a capability, never a field in `jim_state` or an action
every module sees.

### 3. Roles instead of special flags

What the core does with a module because of what it is goes in `module.json` as a role, one word the docs define:

| Today | Becomes |
|---|---|
| `JIM_FLAG_EQ` | `"roles": ["master-eq"]`: the mixer key's T2 opens the first module with it |
| `JIM_FLAG_INPUT_JACK` | the input module's declared route (`"route": "line"`): a cable in the jack chooses the module whose route is the line |
| `JIM_FLAG_DRUM_ENV` | `"roles": ["drum-envelope"]` |
| `JIM_FLAG_WHOLE_SCREEN` | stays a flag: it says how the module draws, which any module may want |

The flags that describe a module's behaviour (`VOICE`, `INPUT`, `TAIL`, `LIVE_LOAD`) stay flags. The build copies
roles and capabilities into the `.jmod` header (ADR 0016 section 2), so the unit never parses JSON.

### 4. Controls without placeholders

A parameter with no name is unused: no block, no help line, no event. `"-"` stops being a convention. The 12-character
limit on names stays: it is the screen's.

## Consequences

- The ABI changes (the radio's actions and state leave, the services come). Under the reset to 1 (until 1.0.0) every
  module is rebuilt with the OS, so this costs nothing but the rebuild.
- The grant file holds capabilities as well as privileges: `<crc> <id> <capability>...`.
- `jimos module info` and the unit's module list show each module's capabilities and which are granted.
- The input modules, the EQ, the mixer, the recorder and the tape change: their flags become roles and capabilities,
  and the FM module uses `config->radio`.
- SAFETY.md S10 gains the Asked tier's rule (what each capability lets a module do, all through the core). It needs a
  dedicated commit.

## Not decided here

- Signed modules, or a catalog of them.
- Whether an Open capability should ever need asking (radio tuning, say). The proposal treats them as harmless,
  because the core mediates them.
