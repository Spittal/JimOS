# ADR 0012: core state and actions (ABI 7)

**Status:** accepted 2026-12-04 by the owner, and built the same night (`lane/core-state`, E141): ABI 7 in module.h.
The plan and its tasks: [docs/plans/core-state.md](../plans/core-state.md).

**As built** (where it differs from or adds to the text below):
- `jim_transport` also carries `grid_q16`: a tick at the tempo, rate 1, in frames as recorded (the tape's bars, and
  what a `LOCATE` counts on).
- `post` takes the module's own state pointer first (`post(self, &action)`), so the host knows who asked.
- The tape's speed encoders are endless: the tape keeps its speed, so the rate set back to 1 is its speed 0 at once,
  with no host-kept value to fall out of step.
- The metronome no longer takes play and stop: its click follows `running`. While the tape counts in, the transport
  runs (the tape says `START`), so the count-in's click is the metronome's; the tape clicks only with no state.
- The shell redraws when the state changes (a view following its store): a tempo's tick length is finished by the
  main loop a pass after the action lands.
- The library's take request (plan task 7b), amended 2026-12-05 with the owner: `JIM_ACTION_TAKE_SAMPLE`, its value a
  sample's id. `jim_sample_entry` gains `id` (the drive index's walk count above the file's place in it), good until
  the drive is walked again: the core looks the path up (`jim_samples_path`) and refuses an id from an older walk,
  so a rebuilt index never loads the wrong file. The reducer leaves it in the work for the main loop (as `LOCATE` for
  the audio path); the shell loads it into the instrument on screen. The platforms' check for the library module,
  `jim_library_take_request` and `jim_os_slot_state` are gone. An amendment, not ABI 8: no module outside the tree
  was built for ABI 7 (published the night before).
- The input's sources, amended 2026-12-07 with the owner (E186): `JIM_INPUT_USB` (2) is a computer's sound over USB
  audio, a third fixed input beside the mic and the line in, and the inputs list's modules start at
  `JIM_INPUT_MODULES` (3; they were 2 and up). A module asking whether the input is a module compares with
  `JIM_INPUT_MODULES` (the samplers did `> JIM_INPUT_LINE`). The source isn't saved, so no setup changes meaning. An
  amendment, not ABI 8: the two modules that read it are in the tree and changed with it.
- The inputs as modules, amended 2026-12-08 with the owner (E212): the mic, the line in, a computer's sound and the FM
  radio are input modules like the library, so `source` is the inputs list's row and `JIM_INPUT_*` is gone. The input
  slice gains `route`, the platform's input the module hears (`JIM_ROUTE_NONE`: the library, which makes its own; mic,
  line, radio, USB), asked with `JIM_ACTION_SET_ROUTE` at the module's init and whenever its page is shown; the core
  switches the platform's input from it (a signal's effect, ADR 0017). A new slice, `radio` (the FM receiver's
  frequency, signal, SNR, busy), is written only by the host from what the platform reports (`HOST_RADIO`); a module
  asks with `JIM_ACTION_RADIO_TUNE` (a frequency in 10 kHz, 64.00-108.00 MHz) and `JIM_ACTION_RADIO_SEEK` (+1, -1),
  requests the reducer leaves for the main loop, as `SET_SAFE_AREA`. `JIM_FLAG_INPUT_JACK` marks the line in by role.
  The samplers ask "does the input make its own sound" as `route == JIM_ROUTE_NONE`. An amendment, not ABI 8: every
  module that reads the input is in the tree and changed with it, and the source isn't saved.

## The owner's answers (2026-12-04)

1. **One truth for "playing":** the transport's `running`. The tape follows it; its reels running down after a stop are
   its own sound, not a second state.
2. **A request that changes nothing** (a second stop while stopped) is the module's own behaviour: the tape hears the
   stop key, sees the transport already stopped and posts `LOCATE` to its loop's start. No counters in the state
   ("over-engineering", the owner). Keys are input, delivered to every module that declares the key, by declaration,
   not by unit ("Keys and requests", below).
3. **Two requests in one chunk:** the last one wins. The state records who sent it.
4. **Modules post from both contexts**, the audio path (`process`, `handle_event`) and the main loop (`idle`, drawing).

## Context

Principle 6 (docs/architecture.md, the owner 2026-12-04): *one state, read by all, changed by asking*. Taking cues
from Pinia and Flux (read-only state, named actions, a reducer), without adopting a framework and without being
dogmatic about it: it is what makes JimOS a stable platform to build on, because no module can corrupt what another
reads and every change has one place it happens.

ABI 6 grew a private door into the core for each kind that needed one (core-state.md, "Why"): `clock_out` for the
clock module, `cue` for the multitrack, `input_gain` for an input module; the shell routes rec, play and stop to the
tape and the clock by name and invents a rec event (velocity 2) only the tape understands. Each was small; together
they couple modules through the core, so the tape's speed, say, is something the core's `follow_clock` knows about.

## Decision

### The flow

```
           config->state (read-only)                 config->post(&action)
 core  ───────────────────────────────►  module  ───────────────────────────►  core
  ▲                                                                              │
  └──────────────── jim_state_reduce(state, action), before each chunk ◄─────────┘
```

Props down, events up. A module never writes shared state; it asks, and the core decides. The shell is not special:
it posts the same actions for the keys it owns.

### The state (`jim/module.h`, `jim_state`)

One struct, published by the core between chunks of at most 64 frames. Every module's config points at it
(`config->state`, const). Slices to start with:

- **transport**
  - `tick`, `tick_fraction`, `frames_per_tick_q16`: today's `jim_clock`, unchanged (it moves into the slice; the
    `config->clock` pointer goes).
  - `tempo_x100`: the tempo asked for. `rate_q16`: the playback rate (the tape's speed; 65536 is as recorded).
    `bpm_x100`: heard, tempo times rate, what the click and the sequencers keep to.
  - `beats_per_bar`, `running`, `armed` (rec held), `recording`.
  - `changed_by`: the slot of the module that sent the last action, for the UI ("tempo moved by tape").
- **input**
  - `source`: the input slot's module in use (mic, line in, the sample library, ...).
  - `monitor`: the input heard or not. `gain_half_db`: asked for; `gain_applied`: what the hardware gave.
- `serial`: increments with each publish, for the main loop's readers (below).

Further slices (the mixer's, a song's) are added by later ABIs the same way: a slice, its actions, its reducer cases.

### The actions

```c
typedef struct jim_action {
    uint8_t type;   /* JIM_ACTION_* */
    uint8_t from;   /* filled by the host: the sender's slot, never trusted from the module */
    uint16_t pad;
    int32_t value;
} jim_action;
int (*post)(const jim_action *a); /* in jim_module_config: 0, or -1 if this chunk's queue is full */
```

| Action | `value` | The reducer |
|---|---|---|
| `SET_TEMPO` | BPM x100 (40-300) | `tempo` set, **`rate` back to 1** (the owner's OP-1 rule, below) |
| `SET_RATE` | Q16 (0.5-2.0) | `rate` set; `bpm` = tempo x rate |
| `SET_METER` | beats a bar (1-16) | set |
| `START` | 0 | `running` = 1 |
| `STOP` | 0 | `running` = 0, `recording` = 0 |
| `ARM` | 0 or 1 | `armed` set (the rec key held) |
| `RECORD` | 0 or 1 | `recording` set |
| `LOCATE` | frames at rate 1 | the tick moved there, on this chunk's first frame |
| `SET_INPUT` | the input slot | `source` set |
| `SET_MONITOR` | 0 or 1 | `monitor` set |
| `SET_INPUT_GAIN` | half dB (-48 to +80) | `gain_half_db` set; `gain_applied` filled by the main loop |

**Amended 2026-12-09 (ADR 0020, E243 and E246):** the input's part of the state (`jim_state.input`) and its actions
(`SET_INPUT`, `SET_MONITOR`, `SET_INPUT_GAIN`, `TAKE_SAMPLE`, `SET_ROUTE`), and the radio's, left the module ABI. A
module reads the input service's state (`config->input->state`) and asks through its requests; the core carries each
as an action only it may post (`core/os/src/state.h`'s `JIM_ACTION_HOST_INPUT_*`), so this reducer still decides, with
the same rules as the rows above. `config.post` now takes the transport's actions, the groove and the safe area.

**Amended 2026-12-09 (ADR 0020, E257 and E258):** the rest left the module ABI: `config.state`, `config.post`,
`jim_state`, `jim_state_read`, `jim_action` and every `JIM_ACTION_*`. The state above is the transport service's
(`config->transport->state`, a `jim_transport_status`: the same fields, without the `transport.` level, published
under the same serial; `jim_transport_read` is the main loop's read), and each action a request of its table
(`jim_transport_tempo` and the rest); the safe area's is the `screen-set` service's. The actions, the queue and this
reducer are as they were, inside the core (`core/os/src/state.h`): a service's request posts one. `changed_by` is no
longer a slot: it is the asking module's `who` (its transport table's; 0 the core), the same for every copy of a module.

**The OP-1's rule for speed and tempo** (the owner): turning the tape's speed is a rate, and the tempo page shows it;
setting the tempo afterwards resets the rate to 1 and gives a new grid, takes recorded before staying where they are,
off it. The tape reads `rate` back as its speed rather than keeping its own, so the snap back needs no message.

**What the tape decides, not the reducer:** when it records. The reducer keeps only `armed` and `running` and sets
`recording` when asked (`STOP` clears it: nothing records stopped); the tape reads them with its own settings (rec +
play, a punch, the loop's end, "rec held + a key") and posts `RECORD` to say what it does, so the state's `recording`
is the truth for everyone else. Tape policy stays in the tape.

**`LOCATE` in frames at rate 1:** the tick it gives is the frames over the tempo's tick length, not the heard one, so
a locate needs no knowledge of the rate (today's `cue` converts with the speed; this drops it). The state keeps no
position in frames: the tick says where the song is, and the tape's head is the tape's.

### Keys and requests

The shell owns the transport keys: rec, play and stop post `ARM`, `START` and `STOP`. The key itself is input, and it
still reaches every loaded module that declares it in `keys` (today it goes to the tape and the clock by unit name).
A module that does something of its own on a key reads the state as it was before the key's request lands: the tape,
hearing stop with the transport already stopped (the second press), posts `LOCATE` to its loop's start. No action is
sent down to modules and the state keeps no request counts.

*Precedent:* an audio plugin host owns the transport and hands each plugin a read-only copy every block (VST3's
`ProcessContext`, CLAP's transport event); a plugin asks for changes (CLAP's transport-control extension:
`request_start`, `request_stop`, `request_jump`) and the host decides. Embedded event frameworks (QP's active objects,
Zephyr's zbus) share no state and talk by queued events. The reducer is a state machine's transition function.

### Posting and publishing

- **Two queues**, one a context: the audio path's (drained by itself, no locking) and the main loop's (one writer,
  one reader: the audio path interrupts it; head and tail volatile, a full queue refuses with -1). 16 actions each a
  chunk.
- **Before each chunk** the audio path drains the main loop's queue, then its own, through `jim_state_reduce`, in the
  order posted: the last request wins. Then it publishes.
- **No division on the audio path.** A tempo's or rate's tick length needs one: the reducer records what was asked,
  the main loop computes the length and posts it (today's `jim_clock_follow`); until then the old length holds.
- **Reading:** in `process` and `handle_event` the state is stable (published before the chunk). In the main loop it
  may change underneath a reader: read `serial`, copy what is needed, read `serial` again, retry if it moved
  (`jim_state_read`, a helper in the ABI).

### What leaves the ABI, what stays

- **Leaves:** `clock_out`, `cue` (`jim_clock_cue`), `input_gain` (`jim_input_gain`), `config->clock` (inside the
  state now), the velocity-2 rec event, the shell's routing of rec, play and stop to named units.
- **Stays a capability, given by flag** (as `motion` is today, not by kind): `tracks`, `album`, `samples`, `motion`.
  A capability is a service or a resource the module owns; the state is what everyone shares.
- **Folded in as they are:** module settings (`settings`, `setting()`, `JIM_EVENT_SETTING`; ABI 6 amendment,
  2026-12-04).
- **No module ids in the core:** the shell finds "the master's EQ" by a declared role, not `org.jimos.eq`.

`JIM_MODULE_ABI_VERSION` becomes 7; a module built for 6 is refused, as every version is.

## Consequences

- The reducer is a pure function, tested alone with tables of state + action -> state.
- The tape and the metronome no longer know of each other or of the core's clock internals; a second multitrack or a
  sequencer that moves the song works the same way, with no new door.
- A module that wants to know what changed compares its last copy; there is no subscription API.
- A chunk of latency for a request posted in the main loop (at most 64 frames, 1.5 ms), as today's clock posts.
- The module developers' documentation must teach the flow (core-state.md, task 11): without it a module author will
  reach for a pointer.
