# ADR 0020: Capabilities and services for modules

**Status:** accepted 2026-12-09 (the owner: "I think this should be a real fundamental thing in JimOS: we build a
really solid core and then literally anything a module touches needs to be exposed to them via a service. I really
like this a lot. And I want to make sure that as we move forward with JimOS this is the whole architecture."). It is
docs/architecture.md's principle 8. Built in the order of section 2; each step's SAFETY.md change in its own commit.
**Amended 2026-12-09** (section 1, "What a manifest declares is given": no owner's grant, no storage limits). **Section 3 replaced
2026-12-09** (no flags, no roles: a type, capabilities and manifest settings; the expression a service).
**Section 3 amended 2026-12-09** (no master-bus effect and no effect settings; the type `master-secondary`; mixer
mode's keys: E300). **Amended 2026-12-10** (the owner's decisions 4 and 5: the type renamed `master`, before the
master's effects, the guard's as an effect: E332). The
owner asked for "a super expressive, flexible, and safe
bunch of APIs for the modules to hook into", after a review of the module system found parts designed when every
module was compiled into the image.

## Context

Every module is a file now (ADR 0018). Isolation is the default and a module that can't run isolated says so in its
manifest (ADR 0019, SAFETY.md S10). The review of 2026-12-09 found four kinds of leftovers. Two are being fixed without a decision: the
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
config).

**What a manifest declares is given** (amended 2026-12-09, E276). As first accepted there were three tiers: Open
capabilities given as declared, Asked ones (`storage`, `screen-set`) each granted by the owner and bound to the file's
CRC, and privileges granted by the owner. The owner removed both grants the same day:

- On capabilities: "just asking for the grant in the manifest file is good enough. I don't think I need to manually
  grant it when I install ... a little bit too much security for a casual user to worry about."
- On privileges: "I actually think that privileged should also just be in the manifest ... only request privilege
  access if you absolutely need to, I think it should be treated just like grants and just be privileged: true. But
  [as] in Docker, it should be highly advised against if you don't need it."

So there is one rule: **a module has what its `module.json` declares, however its file arrives** (install, push, a
file dropped in `modules/`). Nothing on the unit is asked and nothing is kept about it.

| What a manifest declares | What the module gets |
|---|---|
| a capability (`transport`, `time`, `power`, `input`, `output`, `radio`, `motion`, `samples`, `log`, `screen`, `system`, `screen-set`, `storage`, `time-set`, `tracks`, `album`, `midi`, `sends`, `levels`; later `output-set`) | that service's table in its config; every other is null |
| `"privileged": true` | everything, in supervisor mode, outside isolation (ADR 0019) |

- The core carries out every capability's requests, so none reaches hardware: S10's fence holds for any module that
  isn't privileged. The tape, the mixer and the recorder run isolated since their capabilities, `tracks` and
  `album`, are services (E285), and no kind needs `"privileged": true` (E288; ADR 0019).
- The owner's protection is reading what a module declares before installing it: `jimos module install`, `info` and
  `list` print it (the capabilities that change the unit or keep something on it by name, privileged first and
  loudest), and the stack's second page shows it on the unit.
- A capability that could do real harm, if one is ever built, gets its own decision then; nothing in the file
  format or the tools is kept for it now (the header's requests word has the room).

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

| Service | State it reads | Requests | Today | Capability |
|---|---|---|---|---|
| `transport` | tempo, meter, rate, running, armed, recording, the tick clock, the groove | set tempo / meter / rate / groove, start, stop, arm, record, locate | `jim_state.transport`, `.groove`, actions 1-8 and 13 | `transport` |
| `time` | the date and the time of day (the RTC), whether it was ever set, seconds since start | set the date and time (its own capability: `time-set`) | nothing: no module can see the time | `time` |
| `power` | battery percent, charging, low, power on the USB cable, a computer talking on it (E277) | none | nothing: the core's signals only | `power` |
| `input` | the route (mic, line, radio, USB), gain asked and applied, monitoring, the input's peak level, a cable in the input jack | set route, gain, monitor; take a sample | `jim_state.input`, actions 9-12 and 15; no level, no jack | `input` |
| `output` | the speaker on or off, a cable in the output jack, the volume knob, the master's peak and the load meter, what USB sends | speaker on / off, what USB sends (its own capability: `output-set`) | nothing: the core's signals and settings only | `output` |
| `radio` | frequency, signal strength, signal-to-noise, busy; the band's limits | tune, seek up / down | `jim_state.radio`, actions 16-17, seen by every module | `radio` |
| `motion` | x, y, z in milli-g, a reading counter | none | `config->motion`, by flag | `motion` |
| `samples` | the library's folders and files, indexing or not | read a piece of a sample | `config->samples` | `samples` |
| `log` | none | a line at a level, prefixed with the module's id, rate-limited | nothing | `log` |
| `screen` | the safe area, the screen's size, the frame clock | set the safe area (its own capability: `screen-set`) | `jim_ui_safe`, action 14 | `screen` |
| `system` | JimOS's version, storage used and free, each loaded module with its id, version, privileges and CPU share | none | `config->installed` for utilities only; no CPU, no storage | `system` |
| `storage` | its own folder's files | read, write, list, remove inside `data/<module id>/` | nothing | `storage` |
| `midi` | what arrived over USB MIDI, in a ring each reader follows: notes, controllers, program changes, pressure, bend, the clock; a count of frames to time them by; the channels taken and sent on | send a note, a controller, a program change, a bend, pressure, the clock | nothing (the core takes MIDI in for notes) | `midi` (E313) |
| `tracks` | the multitrack's tracks while it processes | none | `JIM_FLAG_TRACKS`, privileged-only when isolated | `tracks` |
| `album` | the recorder's ring and what's saved | none | `JIM_FLAG_ALBUM`, privileged-only when isolated | `album` |
| `sends` | the two buses to the master's send effects, lent while the channels, the tape and the mixer run | none: a module adds into a bus | nothing (the mixer had no sends) | `sends` (E357) |
| `levels` | a peak a chunk of the live sound (the channels summed, before the tape) and of each tape track as the tape plays it | none | nothing (a module reading the tracks' audio needed `tracks`, the tape's buffers) | `levels` (E356) |
| `expression` | its channel's expression: a row of settings (the synth's envelope, play mode, glide, unison, bend range; the drum's dynamic envelope) and a change serial | set a setting | the shell's voice bank, sent as `JIM_EVENT_VOICE` | `expression` (section 3; E283) |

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
`transport` (E257), `screen` and `screen-set` (E258), `system` (E259), `storage` (E270), `motion` and `samples` behind
their capabilities (E272), `time-set` (E278), `tracks` and `album` (E285). The owner's grant of a capability (E273) and of privileges (ADR 0019) were built and then
removed (E276). How each is built is in docs/modules.md, "The
services", and `core/os/src/services.c`. With the transport, `config.state`, `config.post`, `jim_state` and the
numbered actions left the module ABI: a module's config holds its memory, `max_frames` and services.

**As built, where the catalogue said otherwise or didn't say** (E257-E259; for the owner to review):
- **Who asks** (`transport`): a table is a module's own and carries its `who`; the state's `changed_by` is that
  number (0 the core). It is per module, not per copy: two copies of one module share it.
- **A request that changes the unit for everyone is its own capability and its own table** (`screen-set`:
  `config->screen_set`), null unless declared, so one capability is always one pointer.
- **`time-set`** (E278): its own table, `config->time_set`, with one request (a date and a time of day, local as
  the unit keeps them); null where the platform has no clock to set. The core checks the date (2011-01-01 to
  2099-09-18) and hands it to the platform in the main loop; the clock takes it on its own tick, one to two seconds
  later, and the `time` state and signal follow. The platform's own asker (`jimos clock set`) goes the same way.
  It is among the capabilities that change the unit for everyone, which the tools name at install.
- **`tracks`** (E285): `config->tracks`, a state alone: `count`, `lent` and `track[16]`, the buffers of the block
  being made. The multitrack writes them and the mixer reads them in their plain `process()`; `process_tracks`
  left the descriptor. The buffers are lent for the call, as a canvas is to `draw()`. Isolated, the multitrack's
  are in its call's exchange and the core copies them out. A longer tape (a window over a song kept in the storage,
  as the album's) would add the window's frames to this state and a request for the part wanted; the memory is the
  role's share, lent already. Designed (docs/plans/tape.md, "The six-minute tape: the design"; E301): the song is
  numbered chunks and a table in a folder of the core's; the state says what was asked and done; the requests are
  `fetch`, `keep`, `commit` and `table`, each naming a place in the module's lent memory by its offset.
- **`album`** (E285): `config->album`, a state alone: `saved`, `first`, `end`, written by the core in the main
  loop (since then `name`, `named` and, with the recording kept as one WAV and no file beside it, `frames`, `given`:
  docs/modules.md, "The services"). The ring is the recorder's bulk; the core knows the recorder through the contract (`bulk_recording`,
  `bulk_used`, `bulk_wanted`).
- **`samples`, waited for** (E289): the library's page, the one module that listed and read the library at once,
  asks a pass and takes the answer the next (the count; the rows two a pass; the sample two 8 KB reads a pass,
  688 KB a second at the panel's rate against 2.7 MB privileged). With two requests a callback `result` is the
  second's: a request that says how each went would spare the module its mark; not built.
- **`system`'s list is copies** (E288): `installed` is the core's `jim_system_installed` for each module (name,
  kind, state size, how it runs, what it declared), so a utility, isolated, reads no descriptor. `module()`
  is gone; `capability(bit)` stays.
- **No grants** (E276). The storage's `system/privileged` (E273's lines `<crc> <id> privileged` and `grant <crc> <id>
  storage screen-set`) is no longer read or written. A file left on a unit from before is left alone.
- **`storage`** (E270, E276): `data/<id>/`, flat; names by the store's rule, 24 characters. Asked from `idle()` and
  `background()` only, two requests a callback. Every request is answered `JIM_ASKED` and carried out by the main
  loop after the call (then the state's `done` and `result`): a callback's stack is too small for the store's work.
  For an isolated module the core checks its capability, the name, and that the pointer and length lie in its own
  memory. A read is at most 8192 bytes a request.
  - **No limits of JimOS's making** (the owner, 2026-12-09: "let's just not set storage limits unless it becomes a
    problem. Just drop that whole idea."). E270's file size (32 KB), file count (32), quota (256 KB) and ration of
    writes (16, then one every 4 seconds) are gone. A module can fill the storage and can wear the flash by writing
    often; a full store answers `JIM_STORAGE_FAILED`. The state has `used`, `files` and the storage's `free_bytes`.
  - A file is written whole in one request (the store's write is whole and atomic), so its size is bounded by the
    memory the module holds it in. Writing in pieces isn't built. It needs no change to the NAND driver (SAFETY.md
    S3): the platform already streams a file (`jim_hal_store_stream_begin`, `_stream`, `_end`: the album's side as
    it records). It needs deciding: the platform has one stream open at a time, so a module
    writing in pieces and an album being recorded would wait on each other; a stream a module leaves open (stopped,
    unloaded, or it just never ends it) must be ended by the core; and three requests (begin, more, end) in place
    of one.
- **On the unit** (E271, E276): the stack utility's second page (orange, "runs") lists every installed module as
  "privileged", or as "isolated", or by the capabilities it declares that change the unit or keep something on it
  ("storage", "screen-set"), from the system service (`installed`: `runs`, `declared`, `changes`).
- **`samples`** isolated (E272) goes the same way, a read at most 8192 bytes; `motion` is the state alone. The flag
  `JIM_FLAG_MOTION` is gone.
- **`screen`** has the size, the safe area and the panel's refresh (its period and count). Whether a module's own
  page shows is not in it: that is each copy's own and stays the contract's `JIM_EVENT_SHOWN`. `jim_ui_safe()` stays
  in the UI kit for drawing; the service's state says the same.
- **`midi`** (E313) is built as the catalogue says, with one rule the owner set the same day: a note inside JimOS
  stays JimOS's own event with MIDI's numbers, translated once at the USB edge with nothing lost, and the service
  states that mapping as a promise (jim/module.h's table; docs/modules.md). The core goes on playing the notes that
  arrive; the service delivers every message, those too. The clock is delivered and the transport doesn't follow it.
  Not built: choosing the channels (they are state: every channel taken, the keys on channel 1), system exclusive.
- **`sends`** (E357) lends two stereo buses, each feeding one of the master's send effects (its places 9 and 10,
  the mixer key's "fx send 1" and "fx send 2"), inside `process()` while the channels, the tape and the mixer run; a
  bus is null when its send has no effect. A module adds into it, never overwrites. Isolated, the buses are lent in
  the call's exchange and copied back. The mixer sends each track post-fader and post-pan.
- **`levels`** (E356) is read only and cheap: the audio path measures one peak a chunk of the live sound and of each
  track the tape lends to the mixer, only once a module has been given the service, and publishes them after the
  chunk. A modulator runs at a chunk's start, before the tape, so it reads the chunk before's: a chunk late, and the
  same for every module wherever it runs. `tracks` was not the answer: it lends the buffers inside a process() call
  only, a modulator has none, and a follower wants a level, not the samples. No level is held or smoothed: each
  module follows at its own speed. The follower (now `modules/value`) is built on it.
- **`system`** has JimOS's version, the ABI, free memory (shared fast and the largest big block) and, in the module's
  own table, its id and version; `installed` (ADR 0015's list) moved here for utilities. Not built: storage used and
  free, each loaded module's privileges and CPU share, the unit's name (the field is there, null).
- **Per-note expression (MPE; E314)** stands on `midi`: at the USB edge a lower zone's member channels become notes
  with ids and `JIM_EVENT_EXPRESSION` events; the expression has the notes' bend range and what pressure does
  (settings 16 and 17). No new service and no new capability: the instrument gets events, as it gets notes.

**Order of building:** `log` first (the SDK needs it), then `radio` (moving what E212 put in the wrong place), `power`
and `time` (new, read-only, small), `input` and `output`, then `transport` (the biggest move: every sequencer and the
tape read it), then `storage`, `midi`, then `tracks` and `album` with isolation for the tape, mixer and recorder.

### 2a. Libraries, services and the contract: the three things a module uses

Not everything a module uses is a service. There are three kinds, and one question tells a library from a service:
*could two modules using it at once affect each other, or the unit?* An FFT can't: a library. Tuning the radio can:
a service.

| | What it is | Talks to the core | Needs a capability | Examples |
|---|---|---|---|---|
| **Libraries** | pure code a module calls, working only on memory the module holds | no | no: every module, isolated or privileged, calls all of them | `core/dsp` (oscillators, the FFT, filters, envelopes, the voice bank, sample playback, fixed point), `core/gfx` (drawing, paths), `core/ui` (the UI kit), strings |
| **Services** | a window onto something shared, or onto hardware | yes: the core holds the state and carries out the requests | declared in the manifest | section 2's catalogue |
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

### 3. A type, capabilities and settings: no flags, no roles

**Replaced 2026-12-09** (the owner: flags are "a relic of a time before we came up with the capabilities model").
The first version of this section turned some flags into roles and kept the rest. Neither is left: a module has a
**type**, the **capabilities** it declares, and for some types a few plain **settings** in its manifest. Built in
E279-E284.

**The type** is the module's kind (`"kind"` in `module.json`, `kind` in its descriptor): one per module. It says which
place the module can sit in and what the core calls it for. A place holds the first installed module of its type
(the first of its list, which is by name: amended 2026-12-12, ADR 0018) until the owner chooses another (shift + the place's T key lists them); the choice is kept in the saved setup
(amended 2026-12-12: ADR 0018, "The fixed places").

| Type | Its place |
|---|---|
| `synth`, `drum` | a channel's instrument (the synth's, the drum's) |
| `effect` | a channel's or the master's effects rack (T3) |
| `synth-expression`, `drum-expression` | the channel's expression page (T2) |
| `master` | the master's own page and first stage (mixer mode's T2): empty until the owner chooses one |
| `input`, `tape`, `mixer`, `recorder`, `clock`, `note`, `modulator`, `utility` | as before |

**Settings** are facts about one type, in the manifest, with defaults. No type has one today: the two an effect had
(`"master-bus"` and `"effect-list"`, E280) were removed (the amendment below). The tools have one table of every
type's keys and defaults (`tools/mkjmod.py`'s `TYPES`); a key that isn't its type's is refused, and docs/modules.md's
reference by type is written from the table.

**Amended 2026-12-09: no master-bus effect; the type `master-secondary`** (E300; renamed `master` and moved before the
effects on 2026-12-10, below). The owner: "on master, three
should just be the effects rack. Four should be modulators. Two should be a type of module called master secondary.
And I think what I want to put in there is nothing right now but is open for whatever module developers want to do.
So get rid of this idea of the master bus effect because we already have an effects list ... it was stupid in the
first place."

- **Removed:** the effect settings `"master-bus"` and `"effect-list"` (the tools refuse both as unknown keys; the
  header's bits 2 and 3 are written 0 and not read), the master bus's place and its lists, and the system service's
  `settings` word. An effect is an effect: every effects list offers every installed effect. The EQ is an ordinary
  effect and is put nowhere by default: every rack, the master's too, starts empty.
- **Mixer mode's keys:** T1 the mixer (shift + T1: the mixers), T2 the master module (shift + T2: those
  installed, and "none"), T3 the master's effects rack (shift + T3: the effects list), T4 the master's modulators
  (shift + T4: their list).
- **The type** (then `master-secondary`, now `master`) is deliberately open. It is a page in mixer mode, as any
  module's: `draw()` or the kit's blocks, its parameters, taps and keys, `idle()`, the services its manifest
  declares, isolated. Its `process()` is optional. Without one it is a page only, and the audio path never calls it.
  Nothing ships in the type; the place is empty until the owner chooses a module from the list, and an empty place
  costs the audio path nothing (E300's bench, E332's). `modules/trim` was the example and the test fixture until
  2026-12-12; `jimos module new NAME --kind master` writes one.

**Amended 2026-12-10: the type `master`, before the master's effects** (E332; docs/plans/owner-decisions-2026-12-10.md,
decisions 4 and 5). The owner: the master secondary "is renamed master" and sits before the master's effects rack;
the master place "costs nothing and is skipped when empty, and gets the same overload protection (bypass) as
effects". So:

- the type `master-secondary` is `master` everywhere: the manifest's `kind`, the kind `JIM_MODULE_MASTER` (its number,
  14, unchanged: a file built before still loads), `jimos module new --kind master`, the words on screen ("master",
  "masters", "no masters installed");
- with a `process()`, it is given the mixer's stereo sound and returns it in place, before the master's effects, which
  the master's modulators move:

  `channels + tape -> mixer -> the master (T2) -> the master's effects (T3) -> the recorder -> + the click -> out`

  (the click after the recorder, so never recorded: the owner's decision 3 of the same day, E333)

- the overload guard bypasses it as an effect: the newest put or inserted first, its sound passed through, another go
  after a removal.

**What a manifest says travels in the `.jmod` header** (the requests word), never as a C flag: the unit never parses
JSON, and a module's descriptor says nothing the manifest says. A module linked into a host test gets the same facts
from its `module.json` through a generated header.

What each flag became:

| Was | Is |
|---|---|
| `JIM_FLAG_DRUM_ENV` | the type `drum` (a drum is what the drum channel's expression shapes) |
| `JIM_FLAG_VOICE`, `JIM_EVENT_VOICE` | the `expression` service (below) |
| `JIM_FLAG_EQ` | gone: the effect setting `"master-bus": true` at first (E280), removed with the master bus's place (E300): the EQ is an effect |
| `JIM_FLAG_INPUT` | the capability `input` on an instrument: it hears the input channel |
| `JIM_FLAG_INPUT_JACK` | gone, with the behaviour (the owner: "yeah drop the auto switch for line in"): a cable in the jack is the input service's `cable` state, for whoever wants to act on it |
| `JIM_FLAG_TAIL` | gone: a channel's effects always run (E282: the measured cost) |
| `JIM_FLAG_WHOLE_SCREEN` | gone: a utility with its own `draw()` has the whole screen; one drawn with the kit's blocks gets the bar |
| `JIM_FLAG_TRACKS`, `JIM_FLAG_ALBUM`, `JIM_FLAG_LIVE_LOAD` | the tracks and album services (E285) |
| the descriptor's `flags` field itself | gone (E291): 4 bytes less a descriptor; the file header's bytes 40-43 hold the requests word now; the system service's copies give a module's type instead |

**The expression is the core's state behind a service, exactly as the transport is.** How a channel's notes are
played (the synth's envelope, play mode, glide, unison and bend range; the drum's dynamic envelope) was a bank the
shell kept and sent to the instrument as events. Now the core keeps each channel's expression in its state, saved
with the sound; the capability is `expression`:

- **An instrument declares it and reads the state** (`config->expression->state`): one load and a compare a block
  when nothing changed. The per-note work stays the library's (`jim/dsp/voice.h`, `jim/dsp/drum_env.h`). An
  instrument that doesn't declare it plays its own way, and T2 says so.
- **An expression module** (`synth-expression`, `drum-expression`) **is the page**: it shows the state and asks for
  changes (`jim_expression_set`), which the reducer carries out. It keeps no setting itself, so another module of
  its type can take its place and the sound is the same. JimOS's own two (`modules/playstyle`, `modules/drumstyle`)
  are ordinary isolated modules in the default set; the core names no page of its own.
- **A module's table is its own channel's**: a synth and a synth's expression get the synth channel's, a drum and a
  drum's expression the drum channel's. The core fills in the channel; a module can't ask for the other one.
- **With no expression module installed** T2 says so, and notes play with the settings the channel has.

The state is a row of settings with a count (`jim_expression_status`: up to 16 a channel), so the follow-up the
owner asked for (the envelope as a curve the module supplies, velocity and key tracking, mono priority, glide
options, the voice count, microtuning) adds settings without reshaping the service. docs/modules.md lists every
setting with its default and range.

### 4. Controls without placeholders

A parameter with no name is unused: no block, no help line, no event. `"-"` stops being a convention. The 12-character
limit on names stays: it is the screen's.

**Built (E324)**, as one rule: what a type doesn't need may be absent. The core no longer refuses an encoder without
a named parameter (ADR 0007's "names are required" is replaced: a name that is given must be 1 to 12 characters), and
a type with no audio has no `process()`: a note module needs `notes` and a modulator `modulate`, and neither's
`process()` is ever called. docs/modules.md, "What a descriptor must have".

## Consequences

- The ABI changes (the radio's actions and state leave, the services come). Under the reset to 1 (until 1.0.0) every
  module is rebuilt with the OS, so this costs nothing but the rebuild.
- There is no grant file (amended 2026-12-09, E276).
- `jimos module info`, `install` and `list` and the unit's module list show what each module declares.
- The input modules, the EQ, the mixer, the recorder and the tape change: their flags become types, settings and
  capabilities (section 3), and the FM module uses `config->radio`.
- SAFETY.md S10 says what each capability lets a module do, all through the core, and what a privileged module is
  (unfenced). Each change to it is a dedicated commit.

## Not decided here

- Signed modules, or a catalog of them.
- Whether any capability should ever need the owner's yes. None does (section 1, amended); a dangerous one would be
  decided when it is proposed.
