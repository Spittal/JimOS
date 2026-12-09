# ADR 0020: Capabilities and services for modules

**Status:** accepted 2026-12-09 (the owner: "I think this should be a real fundamental thing in JimOS: we build a
really solid core and then literally anything a module touches needs to be exposed to them via a service. I really
like this a lot. And I want to make sure that as we move forward with JimOS this is the whole architecture."). It is
docs/architecture.md's principle 8. Built in the order of section 2; each step's SAFETY.md change (S10's Asked tier)
in its own commit. The owner asked for "a super expressive, flexible, and safe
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
| **Open** | the services that read, or that ask the core for something harmless: `transport`, `time`, `power`, `input`, `output`, `radio`, `motion`, `samples`, `log`, `screen`, `system` (section 2) | always: shown by `jimos module info` and on the unit's module list |
| **Asked** | `storage`, `midi`, `tracks`, `album`, and the requests of an Open service that change the unit for everyone: `time-set`, `output-set`, `screen-set` | the owner grants each, as privileges are granted now (`install --grant storage`, a yes on the unit), bound to the file's CRC |
| **Privileged** | everything, in supervisor mode | the owner, as today (S10); for JimOS's own default set and for drivers |

The core mediates every Open and Asked capability (requests, services), so none reaches hardware: S10 holds for any
module that isn't privileged. A tape, a mixer or a recorder can then run isolated once their capabilities are
services, which is the point of `tracks` and `album`; until then they stay privileged-only (ADR 0019).

### 2. Services: everything a module uses from the OS, in one shape

The owner (2026-12-09): "I really like the service paradigm ... a radio service would be really great. A clock
service. A battery service, audio services even where applicable."

Today a module reaches the OS in four different ways:
- the one big `jim_state` it reads;
- the numbered actions it posts;
- pointers handed over by flag (`motion`, `samples`);
- nothing at all (the battery, the time of day, the jacks: the core knows them as signals, ADR 0017, and no module
  can see them).

One shape replaces them. **A service is a small table in the module's config, given only to a module with its
capability** (null otherwise). Each has the same three parts:

1. **State to read:** a small read-only struct the core keeps current (`radio->state`: frequency, signal, busy).
   Read anywhere, the audio path included.
2. **Requests:** functions that ask the core to change something (`radio->tune(freq)`). The core checks, decides and
   carries it out between audio blocks or in the main loop, as actions are handled now (ADR 0012): a module never
   writes shared state and never touches hardware.
3. **Change:** each service's state is one of the core's signals (ADR 0017), so a page showing it is redrawn when it
   changes, with nothing for the module to poll or subscribe to.

A service a platform doesn't have (no radio, no battery) is null there: a module checks the pointer, never the
platform.

**The catalogue.** "Today" is how a module gets it now.

| Service | State it reads | Requests | Today | Tier |
|---|---|---|---|---|
| `transport` | tempo, meter, rate, running, armed, recording, the tick clock, the groove | set tempo / meter / rate / groove, start, stop, arm, record, locate | `jim_state.transport`, `.groove`, actions 1-8 and 13 | Open |
| `time` | the date and the time of day (the RTC), whether it was ever set, seconds since start | set the date and time (Asked: `time-set`) | nothing: no module can see the time | Open |
| `power` | battery percent, charging, low, on USB power | none | nothing: the core's signals only | Open |
| `input` | the route (mic, line, radio, USB), gain asked and applied, monitoring, the input's peak level, a cable in the input jack | set route, gain, monitor; take a sample | `jim_state.input`, actions 9-12 and 15; no level, no jack | Open |
| `output` | the speaker on or off, a cable in the output jack, the volume knob, the master's peak and the load meter, what USB sends | speaker on / off, what USB sends (Asked: `output-set`) | nothing: the core's signals and settings only | Open |
| `radio` | frequency, signal strength, signal-to-noise, busy; the band's limits | tune, seek up / down | `jim_state.radio`, actions 16-17, seen by every module | Open |
| `motion` | x, y, z in milli-g, a reading counter | none | `config->motion`, by flag | Open |
| `samples` | the library's folders and files, indexing or not | read a piece of a sample | `config->samples` | Open |
| `log` | none | a line at a level, prefixed with the module's id, rate-limited | nothing | Open |
| `screen` | the safe area, the screen's size, the frame clock | set the safe area (Asked: `screen-set`) | `jim_ui_safe`, action 14 | Open |
| `system` | JimOS's version, storage used and free, each loaded module with its id, version, privileges and CPU share | none | `config->installed` for utilities only; no CPU, no storage | Open |
| `storage` | its own folder's files | read, write, list, remove inside `data/<module id>/` | nothing | Asked |
| `midi` | notes and controllers received | send notes, controllers, clock | nothing (the core takes MIDI in for notes) | Asked |
| `tracks` | the multitrack's tracks while it processes | none | `JIM_FLAG_TRACKS`, privileged-only when isolated | Asked |
| `album` | the recorder's ring and what's saved | none | `JIM_FLAG_ALBUM`, privileged-only when isolated | Asked |

- `jim_state` and the numbered actions go away as a module-facing thing: `transport` and `input` are their two
  halves, and the radio's part leaves for `radio`. The core's reducer (ADR 0012) stays as the one place state
  changes; services are its front.
- The audio services (`input`, `output`) give levels as well as settings, so any module can draw a meter or duck to
  the input without being handed raw buffers it didn't ask for.
- `time` makes the owner's example real: a utility that changes the tempo by the time of day reads `time` and asks
  `transport`; the metronome's page follows through the signal.
- A future feature (Bluetooth, a new sensor, the LEDs) adds a service and a capability, never a field every module
  sees.

**Built so far:** `log` (E240), `radio` (E243), `power` (E244), `time` (E245), `input` (E246), `output` (E247),
`transport` (E257), `screen` and `screen-set` (E258), `system` (E259), the grant of each Asked capability by itself
(E273), `storage` (E270), `motion` and `samples` behind their capabilities (E272). How each is built is in docs/modules.md, "The
services", and `core/os/src/services.c`. With the transport, `config.state`, `config.post`, `jim_state` and the
numbered actions left the module ABI: a module's config holds its memory, `max_frames` and services.

**As built, where the catalogue said otherwise or didn't say** (E257-E259; for the owner to review):
- **Who asks** (`transport`): a table is a module's own and carries its `who`; the state's `changed_by` is that
  number (0 the core). It is per module, not per copy: two copies of one module share it.
- **An Asked request of an Open service is its own table** (`screen-set`: `config->screen_set`), null until granted,
  so one capability is always one pointer.
- **Grants** (E273): a line of `system/privileged` is `<crc> <id> privileged` or `grant <crc> <id> storage
  screen-set`; the older `<crc> <id>` still reads as privileged and is written back with the word. Capabilities have
  their own kind of line because a JimOS from before E273 reads a line starting with a CRC as privileges, whatever
  follows the id, and skips any other. A pushed copy is granted for itself
  (`push --grant`). An ungranted Asked capability is a null table and a line in the log; the module loads.
- **`storage`** (E270): `data/<id>/`, flat; names by the store's rule, 24 characters; a file 32 KB, 32 files, 256 KB a
  module (a constant: the owner's own figure per unit isn't built). Writes and removes are rationed, 16 at once
  and one more every 4 seconds: the flash wears. Asked from `idle()` and `background()` only. Every
  request is answered `JIM_ASKED` and carried out by the main loop after the call (then the state's `done` and
  `result`): a callback's stack is too small for the store's work. For an isolated module the core checks its
  capability, that the pointer is its own memory, the name and the sizes.
- **On the unit** (E271): the stack utility's second page (orange) lists every installed module as "privileged", or
  isolated with each Asked capability it declares, granted or not ("storage", "no storage"), from the system service
  (`module`, `capability`: for a utility that isn't isolated). Granting there isn't built.
- **`samples`** isolated (E272) goes the same way, a read at most 8192 bytes; `motion` is the state alone. The flag
  `JIM_FLAG_MOTION` is gone.
- **`screen`** has the size, the safe area and the panel's refresh (its period and count). Whether a module's own
  page shows is not in it: that is each copy's own and stays the contract's `JIM_EVENT_SHOWN`. `jim_ui_safe()` stays
  in the UI kit for drawing; the service's state says the same.
- **`system`** has JimOS's version, the ABI, free memory (shared fast and the largest big block) and, in the module's
  own table, its id and version; `installed` (ADR 0015's list) moved here for utilities. Not built: storage used and
  free, each loaded module's privileges and CPU share, the unit's name (the field is there, null).

**Order of building:** `log` first (the SDK needs it), then `radio` (moving what E212 put in the wrong place), `power`
and `time` (new, read-only, small), `input` and `output`, then `transport` (the biggest move: every sequencer and the
tape read it), then the Asked ones (`storage`, `midi`, then `tracks` and `album` with isolation for the tape, mixer
and recorder).

### 2a. Libraries, services and the contract: the three things a module uses

Not everything a module uses is a service. There are three kinds, and one question tells a library from a service:
*could two modules using it at once affect each other, or the unit?* An FFT can't: a library. Tuning the radio can:
a service.

| | What it is | Talks to the core | Needs a capability | Examples |
|---|---|---|---|---|
| **Libraries** | pure code a module calls, working only on memory the module holds | no | no: every module, isolated or privileged, calls all of them | `core/dsp` (oscillators, the FFT, filters, envelopes, the voice bank, sample playback, fixed point), `core/gfx` (drawing, paths), `core/ui` (the UI kit), strings |
| **Services** | a window onto something shared, or onto hardware | yes: the core holds the state and carries out the requests | declared; some granted by the owner | section 2's catalogue |
| **The contract** | what the core asks of the module: its descriptor and callbacks | the core calls the module | no | `process()`, `draw()`, `handle_event()`, its parameters |

- **Libraries are where performance work goes.** One hand-tuned FFT or oscillator in the core serves every module:
  less memory than a copy in each, and every module gains when it is tuned. A piece of DSP a second module needs
  moves into the library (AGENTS.md, "Adding an engine", 8).
- **A library never reaches hardware or shared state.** A part of one that would is a service instead.
- **The library's surface is designed**, not whatever the headers happen to declare: the SDK's export list holds what
  a module author is meant to call, documented in docs/modules.md, and nothing of the core's own pages.

**The screen: drawn through the contract, with a library, onto a canvas the core lends.** A module doesn't hand a
picture to a screen service. The core calls the module's `draw(state, canvas)` (or `visual`) when its page needs a
frame; the canvas is the core's, lent for that one call. The UI kit and the drawing calls are library code writing
into that canvas, which may be pixels or a list of drawing calls the core plays later (docs/plans/display.md). When
the call returns the canvas is the core's again, and the core alone decides how it reaches the panel: which strips
changed, whether the frame is the same as the last, when it is presented. Isolated, the module can write the canvas
during the call and nothing else (ADR 0019's frame-buffer window). What is shared about the screen and isn't a
picture (the safe area, its size, the frame clock) is the `screen` service.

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
- The grant file holds capabilities as well as privileges: `grant <crc> <id> <capability>...`.
- `jimos module info` and the unit's module list show each module's capabilities and which are granted.
- The input modules, the EQ, the mixer, the recorder and the tape change: their flags become roles and capabilities,
  and the FM module uses `config->radio`.
- SAFETY.md S10 gains the Asked tier's rule (what each capability lets a module do, all through the core). It needs a
  dedicated commit.

## Not decided here

- Signed modules, or a catalog of them.
- Whether an Open capability should ever need asking (radio tuning, say). The proposal treats them as harmless,
  because the core mediates them.
