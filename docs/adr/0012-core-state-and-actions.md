# ADR 0012: core state and actions (ABI 7)

**Status:** proposed 2026-12-04, for the owner's review. Nothing built yet. The plan and its tasks:
[docs/plans/core-state.md](../plans/core-state.md).

## The owner's answers (2026-12-04)

1. **One truth for "playing":** the transport's `running`. The tape follows it; its reels running down after a stop are
   its own sound, not a second state.
2. **Hearing a request that changes nothing** (a second stop while stopped). *Proposed, open:* props down, events up,
   and nothing else. The state counts the transport's requests; a module that cares about a request, not only about
   what changed, compares the count with the one it saw last. No second channel down to the modules ("Requests that
   change nothing", below).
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
  - `position`: the song's position in frames at rate 1 (the multitrack's head), set by `LOCATE`.
  - `starts`, `stops`, `records`: counts of each request, wrapping at 256 (see below).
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
| `START` | 0 | `running` = 1; `starts`++; if `armed`, `recording` = 1 |
| `STOP` | 0 | `running` = 0, `recording` = 0; `stops`++ |
| `ARM` | 0 or 1 | `armed` set (the rec key held) |
| `RECORD` | 0 or 1 | `recording` set; `records`++ |
| `LOCATE` | frames at rate 1 | `position` and the tick moved there, on this chunk's first frame |
| `SET_INPUT` | the input slot | `source` set |
| `SET_MONITOR` | 0 or 1 | `monitor` set |
| `SET_INPUT_GAIN` | half dB (-48 to +80) | `gain_half_db` set; `gain_applied` filled by the main loop |

**The OP-1's rule for speed and tempo** (the owner): turning the tape's speed is a rate, and the tempo page shows it;
setting the tempo afterwards resets the rate to 1 and gives a new grid, takes recorded before staying where they are,
off it. The tape reads `rate` back as its speed rather than keeping its own, so the snap back needs no message.

**What the tape decides, not the reducer:** when it records. The reducer only keeps the requests (`armed`, `RECORD`,
`START`); the tape reads them with its own settings (a punch, the loop's end, "rec held + a key") and posts `RECORD` to
say what it does, so the state's `recording` is the truth for everyone else. Tape policy stays in the tape.

**`LOCATE` in frames at rate 1:** the tick it gives is the position over the tempo's tick length, not the heard one,
so a locate needs no knowledge of the rate (today's `cue` converts with the speed; this drops it).

### Requests that change nothing

A second stop while stopped changes no state, but the tape answers it (back to the loop's start, the owner). The
state counts `starts`, `stops` and `records`; a module keeps the count it saw last and acts when it moves. Everything
stays props down: a module learns only from the state, and there is no second channel of actions sent down to it.

*The alternative not taken:* the host broadcasts each action to every module as an event (Flux's dispatcher handing
every action to every store). It is closer to Flux, but it is a second way in, events arrive in two contexts, and a
module's behaviour would then depend on actions it saw as well as on state. To be revisited if the counts multiply.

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
