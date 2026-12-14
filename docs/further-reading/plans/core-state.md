# Core state: one read-only state, changed only by requests (ABI 7)

> **Moved (2026-12-09; ADR 0020, section 3).** The flags this plan gives things by (`JIM_FLAG_VOICE`, `_EQ`,
> `_TRACKS`, `_ALBUM`, `_MOTION`) are gone: a module has a type and capabilities, each a service in its config
> (docs/modules.md, "The manifest by type", "The services"). The voice bank is the expression service (E283),
> and mixer mode's T2 is no longer the master's EQ but the type `master` (E300).

**Status:** built 2026-12-04 (ABI 7, [ADR 0012](https://github.com/Spittal/JimOS/issues/12), accepted; E141): tasks 1-10
done; 7b done 2026-12-05 (E142); 11 open (below).

**The owner's answers (2026-12-04):** `running` is the one truth for "playing" (the tape follows it); the last
request in a chunk wins; modules post from the audio path and the main loop. A request that changes nothing
(stop while stopped) is the module's own: it hears the key and posts (no counters in the state).

## Why

The owner (2026-12-04): the core should hold one state that every module reads and interprets, changed only by
requests a module sends; no kind of module should get a private channel into the core. Taking cues from Pinia and
Flux (read-only state, named actions, a reducer), without adopting a framework.

Today several module kinds have their own door into the core, and the shell knows which modules sit behind which
keys:

| Where | What | The smell |
|---|---|---|
| `jim_module_config.clock_out` | the clock module writes its tempo, meter and running | a door for one kind (`JIM_MODULE_CLOCK`) |
| `jim_module_config.cue` (`jim_clock_cue`) | the multitrack moves the clock and scales its tempo | a door for one kind (`JIM_MODULE_TAPE`); the core's `follow_clock` knows the tape's speed is a rate |
| `os.c`, the transport keys | rec, play and stop are sent to `JIM_UNIT_TAPE` and `JIM_UNIT_CLOCK` by name, from every page | the shell routes to named units instead of changing a transport state everyone reads |
| `os.c`, rec held + a key | the shell sends the tape a made-up rec event (`velocity` 2) | a private protocol between the shell and one module |
| `jim_module_config.input_gain` | a sampler writes the input's gain, the core applies it | a mailbox per capability; the input's other state (source, monitoring) lives in `os.c` (`os.source`, `os.line_in`, `os.monitor`) and the HAL |
| `os.c`, T2 on the mixer key | finds the master's EQ by its id, `org.jimos.eq` | the core names a module |
| `platform/op1/src/os_main.c`, `platform/sim/main.c` | each main loop checks whether the input slot holds `jim_engine_library` and calls `jim_library_take_request` on its state, then `jim_os_take_sample` | the platform names a module and reaches into its private state; the library's orange click ("into the sampler on screen") is a request with no action |
| `jim_module_config.tracks`, `.album` | the mixer's track count, the recorder's ring | services rather than state: fine as capabilities, but given by kind; better by flag, as `motion` is |

## The shape

Described once, in [ADR 0012](https://github.com/Spittal/JimOS/issues/12): the state's slices (transport, input), the
actions, the reducer, posting from both contexts, keys and requests, what leaves the ABI and what stays a capability.

## The words, mapped (Flux, Pinia, Redux)

So the design is read the way the owner means it (2026-12-04, after an agent proposed a counter in the state for "stop
pressed again": events encoded as state, which none of these do):

| JimOS | Flux / Pinia / Redux | What it means here |
|---|---|---|
| the core's state | the one store (Pinia store, Redux store) | read-only to modules; one store, so no Flux-style "every store gets every action" |
| `jim_state_reduce` | Redux reducer, Flux store callback | a pure function, a state machine's step; no side effects: a division or the hardware's gain is finished by the main loop, as middleware would |
| an action (`STOP`, `LOCATE`) | an action, "an event, not a setter" (Redux style guide) | what was asked for; the reducer decides. Logic about the core's own state goes in the reducer (`SET_TEMPO` resets `rate`) |
| a module | a component (Flux view) | reads the state, handles its own input (keys, encoders), posts actions |
| a module reading the state, then posting | a thunk with `getState`, a Pinia action | the module's own policy: stop with the transport already stopped posts `LOCATE` to the loop's start |
| a module's state (the tape's loop, its takes) | a component's local state | not in the core: only what others read is shared |
| `config->state` changing | a store's change event, `$subscribe` | modules compare with their last copy; nothing is pushed down to them but state |

The rule of thumb: **if a decision needs only the core's state, it is the reducer's; if it needs a module's own state,
the module reads the core's state and posts.** Never encode an event in the state (a counter of presses) to reach a
module: the module hears its input itself.

 (2026-12-04, the OP-1's)

- Turning the tape's speed is a **rate**: the tempo page shows it (everything reacts at that speed).
- Setting the **tempo** afterwards resets the rate to 1 (the tape's speed slider snaps back to 0) and gives a new
  beat grid; takes recorded before stay where they were, off the new grid, playing as recorded.
- The same holds with the tape at 0: a new tempo is a new grid, the old takes off it.
- In the reducer: `SET_RATE` sets `rate`; `SET_TEMPO` sets `tempo` and `rate = 1`. The tape reads `rate` back as its
  speed rather than keeping its own, so the snap back needs no message to it.

## Looked at and left alone (2026-12-04)

- **The slot graph by unit** (`audio.c`: tape before mixer, the input, the recorder, the click last: E333): the signal's
  topology, as a DAW's buses are, not shared state.
- **The shell's keys to slots** (mode → unit, the over pages, the slot lists): navigation, the shell's own job.
- **Kind checks when a module is put in** (a modulator's parameters, a synth's keys): validation.
- **The voice bank** (`JIM_FLAG_VOICE`, `JIM_EVENT_VOICE`): a capability by flag, the host keeping it.
- **Engines' getters** (`jim_sampler_page`, `jim_eq_spectrum`, ...): read only by tests.
- **Which instrument the keyboard plays** (`keyboard_channel()`, the octave): the shell's for now; a slice if a module
  ever needs it (a sequencer following the keyboard).

## Tasks

1. **ADR 0012: core state and actions (ABI 7).** The slices, the actions, the reducer, the conflict rule, what
   leaves the ABI (`clock_out`, `cue`, `input_gain`), what stays a capability (`motion`, `tracks`, `album`, the sample
   library). Owner review before code.
2. **The transport slice and its reducer** (`core/os/src/state.c`, tests): today's clock counter inside it;
   `LOCATE` from `jim_clock_locate`; `SET_RATE` and `SET_TEMPO` with the owner's rule above.
3. **The metronome posts** `SET_TEMPO`, `SET_METER`, `START`, `STOP`; reads `bpm`, `tempo` and `rate` to draw.
   `clock_out` removed.
4. **The tape posts** `SET_RATE` (its speed), `LOCATE` (play, a loop going round, jumps, the count-in's end),
   `RECORD`; reads `rate` as its speed and `running`, `armed` and `recording`. `cue` removed.
5. **The shell's transport keys post actions** (`START`, `STOP`, `ARM`, `RECORD`) instead of sending keys to the tape
   and the clock by unit; "rec held + a key" becomes `RECORD` posted before the note. The velocity-2 rec event leaves the
   ABI.
6. **The input slice:** source, monitoring and gain move out of `os.c` and the `input_gain` mailbox into the state;
   the inputs list posts `SET_INPUT`, the mic key `SET_MONITOR`, the samplers `SET_INPUT_GAIN`.
7. **No module ids in the core:** T2's "the master's first EQ" by a flag or a declared role, not `org.jimos.eq`.
7b. **The library's "take this sample" as an action:** `TAKE_SAMPLE` (the library's index), posted by the library;
   the core loads it into the keyboard's sampler as `jim_os_take_sample` does now. The platform loops' check for
   `jim_engine_library` and `jim_library_take_request` go (found in the owner's sanity check, 2026-12-04).
8. **Capabilities by flag, not kind:** `tracks` and `album` given by `JIM_FLAG_*`, as `motion` and `input_gain` are.
9. **Module settings** (built as an ABI 6 amendment, 2026-12-04: `settings`, `setting()`, `JIM_EVENT_SETTING`)
   folded into ABI 7 as they are.
10. **ABI 7:** `JIM_MODULE_ABI_VERSION` 7, every in-tree module rebuilt; `docs/further-reading/plans/m4-modules.md` and the module
    template updated; the Blackfin tests and benchmarks run (`./jimos check --device --full`).
11. **Documentation for module developers** (the owner, 2026-12-04: the full docs come later; this must not be missed
    there). Written with ABI 7, in `docs/further-reading/plans/m4-modules.md` now and carried into the module developers' guide (M8):
    - **The flow:** state down, actions up (props in, events out); a module never writes shared state and never asks
      for a pointer into the core. Why: the platform stays stable when no module can corrupt what another reads.
    - **Reading the state:** what each slice holds and its units; stable inside `process` and `handle_event`;
      `jim_state_read` (the `serial` check) in the main loop; compare with a last copy to see what changed.
    - **Posting:** each action, its `value`, what the reducer does with it; from either context; -1 when the chunk's
      queue is full; it lands before the next chunk, the last request winning; `changed_by` names the sender.
    - **Keys and requests:** a key is input to every module that declares it; the shell posts the transport's requests;
      a module's own answer to a key reads the state first (the tape's stop twice as the worked example).
    - **Rate and tempo:** the OP-1 rule, `bpm` = tempo x rate, `LOCATE` in frames at rate 1, a worked example of a
      multitrack and a sequencer keeping to one grid.
    - **State or capability:** shared state is read and asked for; a capability (`tracks`, `album`, `samples`,
      `motion`) is given by flag and owned by the module; module settings are the module's own state.
    - **Policy stays in the module:** the tape decides when it records from `armed` and its settings; the reducer keeps
      requests, not tape rules.
    - The template `jimos new` makes (m4-modules.md, the developer kit) reads the state and posts, so a new module
      starts right.
    - A session in `tests/ui/` and a host test that show a module following the state, to point the guide at.

## Where the tasks stand (2026-12-04)

- **Done:** 1 (the ADR), 2 (the reducer, `core/os/src/state.c`, `tests/test_state.c`), 3 (the metronome), 4 (the tape),
  5 (the shell's transport keys; the velocity-2 rec event gone), 6 (the input slice), 7 (T2 by `JIM_FLAG_EQ`), 8
  (`JIM_FLAG_TRACKS`, `JIM_FLAG_ALBUM`), 9 (module settings as they were), 10 (ABI 7; check.sh --device; a RAM run).
- **Done, 7b (2026-12-05, the owner: "give each sample a number"):** `TAKE_SAMPLE` with a sample's id from the drive
  index (an id from an older walk refused); the platforms no longer know the library (ADR 0012's amendment, E142).
- **Open, 11:** the module developers' guide (below, "For module developers", is its first draft).

## For module developers (task 11's first draft)

- **Your own state is yours, and most of a module is local state.** Keep whatever you need in your own struct and
  change it as you like: a synth's voices and filters, the tape's loop points, takes, head and speed setting, a
  sequencer's steps, your settings, what's on your screen. The core never sees it and nobody else can touch it. Only
  what other modules have to read goes in the core's state: the tempo, playing or not, the input. Ask yourself, "does
  anyone else need to read this?" If not, it stays local. If so, it's shared: read it from the state and change it by
  posting.
- **Where your state lives is the core's** ([docs/memory.md](../../memory.md), ADR 0013): memory is given by role, and
  your state may be moved between `process()` calls, so keep no pointers into your own state (pointers to your bulk
  and to a service's table or state are fine). `load()` gets 8-byte-aligned data.
- **Read** the transport service's state (since E257: `config->transport->state`, a `jim_transport_status` in
  `jim/module.h`; the capability `transport`): `clock` (ticks, heard tempo, meter, running), `tempo_x100`, `rate_q16`,
  `grid_q16`, `armed`, `recording`, `changed_by`; `groove` (the song's feel, ADR 0014: a module that plays steps holds
  each back and scales its velocity with `jim/dsp/groove.h`, [groove.md](groove.md)). In `process` and `handle_event`
  it holds still. From the main loop (draw, idle) copy it with `jim_transport_read`.
- **Ask** with the service's requests: `jim_transport_tempo`, `_meter`, `_rate`, `_start`, `_stop`, `_arm`, `_record`,
  `_locate`, `_groove`. The input (its route, gain, monitoring, a sample taken) is the input service's since E246
  (ADR 0020; docs/modules.md, "The services"). From any context; -1 when the value is refused or the queue is full
  (16 a chunk). It lands before the next chunk; the last request wins. Never keep a pointer you write through.
  `config->state` and `config->post` are gone: the actions and the reducer are the core's own now.
- **React** by comparing with what you saw last (the tape's `seen_running`): the state changing is the only thing that
  comes down. Your own keys come to you as events; what a key means for you is yours (the tape's stop twice reads the
  transport, then posts `LOCATE`).
- **Echoes:** what you post comes back in the state a chunk later; keep what you posted (the tape's `rate_posted`) so
  your own change isn't taken for someone else's.
- **Rate and tempo:** heard = tempo x rate; a tempo set resets the rate to 1; count your bars on `grid_q16` (frames as
  recorded), `LOCATE` in the same frames.
- **State or capability:** the state is what everyone shares; a capability is given by flag and yours alone
  (`JIM_FLAG_TRACKS`, `JIM_FLAG_ALBUM`, `JIM_FLAG_MOTION`, the sample library); your settings are your own state.
- **Testing:** `tests/support/state_host.h` is a host in a few lines: the real reducer, a log of what you posted.

## Order of the work

Each step a commit on `lane/core-state`, the tests and goldens passing at every one:

1. ADR 0012 (this plan's task 1), the owner's review.
2. The reducer alone, with its tables (task 2).
3. The state published and `post` in every config; the old doors (`clock_out`, `cue`, `input_gain`) turned into actions
   inside the core, so nothing moves on screen or in sound. Benchmarks unchanged.
4. The modules one at a time (tasks 3-6), each removing its door's adapter.
5. Tasks 7-8, then ABI 7 (tasks 9-10), the developer documentation (task 11), a RAM run on the unit.
