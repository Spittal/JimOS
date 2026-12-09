# Writing a module

A JimOS module is a synth, an effect, a sequencer, a tape or any other piece the OS plays. It's a folder of C, built into
one `.jmod` file. The unit loads that file from its storage's `modules/` folder ([ADR 0018](adr/0018-module-files.md)).
This guide is for anyone writing one, inside the JimOS tree or in a folder of their own.

## What a module uses: libraries, services and the contract

A module uses three kinds of thing ([ADR 0020](adr/0020-module-capabilities-and-services.md), section 2a). Each has its
own shape:

- **The contract** (`jim/module.h`, the module ABI: [ADR 0007](adr/0007-one-module-abi.md)) is what you give the OS.
  - It is one `const jim_module` descriptor with your id, kind, name, parameters and memory.
  - It also holds the callbacks the OS calls: `init`, `handle_event`, `process`, and optionally `draw` or `visual`,
    `show`, `save`, `load` and others.
  - Until JimOS 1.0.0 it is always ABI 1, and a module is built for the JimOS it runs on.
- **Libraries** are code you call directly, as you would any C library: fixed point, oscillators, filters, envelopes,
  the FFT, drawing and the UI kit.
  - They have no state of their own: everything they work on is yours, in your state.
  - The exact list is the export table, `core/os/exports.list`, reviewed and grouped by header. A module file that
    imports anything else is refused when it is built.
- **Services** are what the OS does for you: write a line in its log, and later read the transport, the time and the
  samples.
  - Each service is a small table of function pointers in your `config`, for example `config->log`.
  - You get one only when `module.json` declares its **capability**. Without it the pointer is null.
  - Open capabilities are always granted. Asked ones need the owner's yes. Privileged means everything, and only the
    owner grants it (ADR 0020, section 1).
  - Built so far: `log`, `radio`, `power`, `time`, `input`, `output`.

The state is yours. The OS gives you memory by role (your `state`, `bulk` for big buffers) and may move it between
calls, so keep no pointers into it.

You read the OS's shared state (`config->state`: the transport, the groove) and ask for changes with
`config->post(...)`. The core decides; you never write its state (docs/architecture.md, principle 6).

## Your first module

You need the **SDK**, a folder with everything for building a module:
- the published headers;
- the export table;
- the toolchain's location;
- the host libraries for tests;
- one command, `jimos-module`.

Someone with a JimOS checkout makes one:

```sh
./jimos sdk export ~/jimos-sdk        # or `./jimos sdk path`: build/sdk, made or refreshed as needed
```

`jimos sdk export --help` lists what it holds. From then on, you need no JimOS source tree:

```sh
~/jimos-sdk/bin/jimos-module new hum                 # a synth in ./hum (--kind effect for an effect; NAME [DIR])
~/jimos-sdk/bin/jimos-module test hum                # its tests, on this computer
~/jimos-sdk/bin/jimos-module build hum               # hum/build/com.example.hum-0.1.0.jmod (the unit's) and .sim.jmod
~/jimos-sdk/bin/jimos-module info hum/build/com.example.hum-0.1.0.jmod   # its header: kind, sizes, stack, capabilities
```

In a checkout, `./jimos module new hum [--kind effect] [DIR]` does the same, and `./jimos module build|test|info DIR`
hand a folder outside `modules/` to the SDK.

`new` writes a module that works from the first build:
- `module.json`;
- `hum.c`: a polyBLEP saw through a state-variable lowpass, shaped by an ADSR, with four parameters (cutoff, resonance,
  release, level), a picture through `visual`, the cutoff as a note name through `show`, and "hello from hum" in the
  log;
- `include/jim/engines/hum.h`;
- `tests/test_hum.c`: a note sounds, block-size invariance, and silence after the release;
- a `CMakeLists.txt` for when the folder moves into a JimOS tree's `modules/`.

An effect starts as a tone control, a dry/wet mix and a level, passing its input unchanged at its initial values.

**Hear it in the simulator:**

```sh
./jimos sim                                          # in a checkout; it watches build/host/sim-modules/
~/jimos-sdk/bin/jimos-module push hum                # the .sim.jmod into that folder: it loads at once
```

Equivalently, from a checkout: `./jimos module push ~/hum --target sim [--modules WATCH]`. A synth is then on the
synth key's list, and an effect on the effects list. `./jimos screenshot`, `./jimos ui` and a session in `tests/ui/`
(`./jimos test`) see it as they see JimOS's own.

**On the unit:**

```sh
./jimos module push ~/hum --target device      # into RAM, to try it: gone at power-off
./jimos module install ~/hum --target device   # into the storage's modules/ folder: loads now and at every start
./jimos module remove com.example.hum --target device
./jimos log --target device --for 10           # "info  com.example.hum: hello from hum"
```

Both take the `.jmod` the SDK built in `~/hum/build/`. A module from outside runs **isolated** unless the owner grants
it privileges (below).

**Make it yours:**
1. Change `id` to a reverse domain you own (`com.yourname.hum`), in `module.json` and the descriptor; it is the
   module's name forever.
2. Rename the parameters; their names are the help.
3. Write your sound.

## module.json

```json
{
  "schema": 1,
  "id": "com.example.hum",
  "version": "0.1.0",
  "kind": "synth",
  "abi": 1,
  "name": "hum",
  "description": "A saw through a lowpass, one voice.",
  "license": "MIT",
  "authors": ["You"],
  "capabilities": ["log"]
}
```

The manifest is [ADR 0016](adr/0016-module-manifest.md)'s.

- `id`, `kind`, `name` and `abi` are also in the descriptor. They must be equal, and the build checks it. The
  descriptor stays what the unit runs.
- `version` is semver, with ADR 0016's rules:
  - *major* when a saved sound may sound different or a control moved;
  - *minor* when something was added that leaves every saved sound as it was;
  - *patch* for a fix that changes neither.
- `description` is one line, at most 160 characters. `name` is at most 12 (`JIM_NAME_MAX`).
- Optional fields:
  - `capabilities`: the services you use (ADR 0020). Each is written into the file's header, in the requests word's
    bits 8-31. Known: `log`, `radio`, `power`, `time`, `input`, `output` (all Open). A name ADR 0020 plans but JimOS doesn't build yet is refused, saying so.
  - `bulk_min`: the least big memory it can work with (ADR 0013, 4; at most its `bulk_size`; absent: all or nothing).
  - `cpu`, once the measuring tool exists (ADR 0016 section 4).
  - `"privileged": true`, to ask for privileges. Only the owner grants them.
- Never in it: what the build knows better (state size, `bulk_size`, flags, `state_version`, the stack, the imports).
  `jimos module info` shows them, computed.

## The libraries

One line for each published header. The SDK's `lib/exports.list` names every function in each.

| Header | What it gives |
|---|---|
| `jim/module.h` | the contract: the descriptor, events, actions, the config, the services' tables, `JIM_COLD` |
| `jim/dsp/fixed.h` | `q31`/`q15`, saturating add and multiply, `q31_soft_clip`, `q31_crossfade`, `JIM_INLINE` (inline) |
| `jim/dsp/osc_sine.h` | the sine oscillator: a phase accumulator, a table, a note's phase increment |
| `jim/dsp/osc_blep.h` | the band-limited sawtooth (polyBLEP, two- and four-point) and its level for an increment |
| `jim/dsp/svf.h` | the zero-delay-feedback state-variable filter: design from a pitch and a damping, `jim_svf_step`, `jim_svf_lowpass` |
| `jim/dsp/env.h` | the ADSR envelope at control rate (gate on and off, one tick at a time; inline) |
| `jim/dsp/drum_env.h` | the drum channel's dynamic envelope, for a drum source |
| `jim/dsp/voice.h` | the shared voice bank: eight voices, glide, unison, bend, the OP-1's voice modes |
| `jim/dsp/pitch.h` | semitones and cents into a playback rate or a phase increment (`JIM_PITCH_SEMITONE`) |
| `jim/dsp/sample.h` | sample playback and recording: heads, steps, gain, reversing |
| `jim/dsp/fft.h` | the FFT: complex and real transforms, a Hann window, magnitudes in dB |
| `jim/dsp/groove.h` | the song's groove as a sequencer reads it (`config->state`'s `jim_groove`) |
| `jim/dsp/ring.h` | a ring of words: a delay line in bulk memory, read and written in bursts (inline) |
| `jim/dsp/scope.h` | a scope's capture: min/max columns fed from `process()` (inline) |
| `jim/dsp/tick.h` | the transport's clock inside a block: where the next tick starts (inline) |
| `jim/gfx.h` | drawing on the lent canvas: rectangles, images, text, colours, small string helpers (`jim_decimal`, `jim_str_copy`) |
| `jim/path.h` | vector paths: lines, curves, arcs and circles, stroked or filled, antialiased, in `JIM_SUB` sub-pixels |
| `jim/ui.h` | the UI kit: a page's blocks, lists, empty states, big values, scopes, meters, icons, the encoders' colours |
| `jim/input.h` | keys and encoders by name (`JIM_ENCODER_1`...), as events carry them |

`ui.h` still declares some of the core's own page builders. The export table doesn't have them, so a module that
calls one fails to build with the name.

An oscillator, a filter and an envelope: the heart of the scaffolded synth. `init` designs the filter and the envelope,
a note sets `increment` and opens the gate, and `process` runs:

```c
#include "jim/dsp/env.h"
#include "jim/dsp/osc_blep.h"
#include "jim/dsp/pitch.h"
#include "jim/dsp/svf.h"

/* on a note: */
s->increment = jim_pitch_increment(note * JIM_PITCH_SEMITONE);
s->norm = jim_blep_norm_for(s->increment);
jim_adsr_gate_on(&s->env);
/* the filter, when a control moves (main loop or event, not per sample): */
s->coefs = jim_svf_design(cutoff_pitch, jim_svf_damping(resonance));

/* process(): */
jim_svf filter = s->filter;                  /* in a local around the loop */
for (uint32_t n = 0; n < frames; n++) {
    if (s->tick_left-- == 0) {               /* the envelope at control rate, every 32 frames */
        s->level = jim_adsr_tick(&s->env, &s->shape);
        s->tick_left = 31;
    }
    const q31 saw = jim_blep_saw(s->phase, s->increment, s->norm);
    s->phase += s->increment;
    const q31 out = q31_mul_q31(jim_svf_lowpass(&filter, &s->coefs, saw >> 1), s->level);
    out_left[n] = out_right[n] = out;
}
s->filter = filter;
```

A piece of DSP a second module needs moves into the libraries (`core/dsp`), with its semantics, tests and a 64-bit
reference; then both call it (AGENTS.md, "Adding an engine").

## The services

A service is a table in `config`, or null if `module.json` doesn't declare its capability or the platform lacks it.
Call one through its helper, which checks for null. Keep the pointer in your state at `init`. It points at the core's
table, not into your state, so the state can still move.

Every service but the log has the same three parts (ADR 0020, section 2):

- **State**: `service->state`, a small read-only struct the core keeps current. Read it anywhere, `process()`
  included. Each field is whole; two fields may be a moment apart.
- **Requests**: functions that ask the core for a change. They return 0 (asked) or -1 (refused: a value out of range,
  or the core's queue full). The core decides and carries the request out between audio blocks or in the main loop,
  so the state follows a little later: show the state, not what you asked for.
- **Change**: the state's settings are among the core's signals (ADR 0017), so your page is drawn again when one
  changes. Nothing to poll or subscribe to. What moves all the time (a level, the seconds) is not signalled: a page
  showing it says so with `animating`.

| Service | Capability | State (`->state`) | Requests |
|---|---|---|---|
| `config->log` | `log` | none | `jim_log(log, level, text)` |
| `config->radio` | `radio` | `freq`, `freq_min`, `freq_max` (10 kHz), `rssi`, `snr`, `busy` | `jim_radio_tune(radio, freq)`, `jim_radio_seek(radio, direction)` |
| `config->power` | `power` | `percent`, `charging`, `low`, `usb` | none |
| `config->time` | `time` | `year`, `month`, `day`, `weekday`, `hour`, `minute`, `second`, `set`, `day_seconds`, `uptime_s` | none (setting the clock: later, the owner's grant) |
| `config->output` | `output` | `speaker`, `cable`, `usb_input`, `volume`, `load`, `peak` | none (the speaker and USB out: later, the owner's grant) |
| `config->input` | `input` | `route`, `monitor`, `cable`, `gain_half_db`, `gain_applied`, `peak` | `jim_input_route(input, route)`, `jim_input_gain(input, half_db)`, `jim_input_monitor(input, on)`, `jim_input_take(input, id)` |

Isolated or privileged, a service works the same. Isolated, a request leaves your call in its exchange with the core
and is taken after the call, if your file declares the capability (16 requests and posts a call).

**`log`** (Open): a line in JimOS's log, which `jimos log` reads on the unit and the simulator prints on stderr.

```c
s->log = config->log;                                   /* in init */
jim_log(s->log, JIM_LOG_INFO, "hello from hum");        /* JIM_LOG_DEBUG, _INFO, _WARN, _ERROR */
```

- The core prefixes your id: `[  12.345] info  com.example.hum: hello from hum`.
- A line has at most `JIM_LOG_LINE_MAX` (63) characters. The rest is cut, and control characters become spaces.
- You may call it from anywhere, `process()` included. It only copies the line into a queue, and the main loop writes
  it out. The audio path's queue holds 8 lines and the main loop's 32. When a queue is full, the line is lost, and the
  core says how many were.
- It is rate-limited per module: a bucket of `JIM_LOG_BURST` (20) lines, refilled at `JIM_LOG_RATE` (10) a second.
  - A line over the rate is dropped.
  - The next line let through is preceded by "N lines suppressed (over its rate)".
- `write` returns 0 if the line was queued and -1 if it was dropped.
- Isolated, a line goes out through the call's exchange with the core: two lines a call, the rest dropped. Privileged,
  it is a direct call.

**`radio`** (Open; null on a platform without a receiver): the FM receiver.

```c
s->radio = config->radio;                               /* in init */
jim_radio_tune(s->radio, 9370);                         /* 93.7 MHz; jim_radio_seek(s->radio, +1): the next station up */
```

- Frequencies are in 10 kHz. `state->freq` is what the receiver is tuned to (0 until it has said), within
  `state->freq_min` to `freq_max` (64 to 108 MHz); a tune outside them is refused.
- `state->rssi` (dBuV) and `state->snr` (dB) are the signal; `state->busy` is 1 while it powers up, tunes or seeks.
- The receiver is powered while the input's route is the radio. The state follows what it reports, ten times a
  second then.
- The FM input module (`modules/input_radio`) is built on it.

**`power`** (Open; null on a platform with no battery): the battery, read only.

```c
s->power = config->power;                               /* in init */
if (s->power && s->power->state->low) { /* about to run out: save what matters */ }
```

- `state->percent` is the charge, 0 to 100, an estimate; -1 until the platform has read it.
- `state->charging`, `state->low` (the unit goes to standby soon) and `state->usb` are 0 or 1. `usb` is "on USB
  power" as far as the platform can tell: on the OP-1 a computer's traffic on the port, or the battery charging (a
  charger with a full battery reads 0).
- The core keeps it from the gauge about once a second.

**`time`** (Open): the date and the time of day from the unit's real-time clock, and the time since JimOS started.
Read only.

```c
s->time = config->time;                                 /* in init */
const jim_time_status *t = s->time->state;              /* t->hour, t->minute; t->uptime_s */
```

- `state->year` (2026), `month` (1-12), `day`, `weekday` (0 Monday to 6 Sunday), `hour`, `minute`, `second`.
- `state->set` is 0 when the clock only counts from its reset: the date then means nothing. A set clock can still be
  wrong; JimOS doesn't set it yet (that will be a capability the owner grants).
- `state->year` is 0 on a platform with no clock. `state->uptime_s` counts on every platform.
- In the main loop (`draw`, `idle`, `show`) the fields agree with each other. In `process()` read `day_seconds`
  (seconds since midnight) or `uptime_s`: one word each.
- The change signal follows the minute. A page showing seconds says `animating`.
- `modules/status` is the example: a utility page with one row for each of these services' states.

**`input`** (Open): the input channel. Which of the platform's inputs it hears, its gain, whether it is heard with
the other channels, its level, and whether a cable is in the input jack.

```c
s->input = config->input;                               /* in init */
jim_input_gain(s->input, 12);                           /* +6 dB asked; s->input->state->gain_applied follows */
```

- `state->route` is a `JIM_ROUTE_*`: `MIC`, `LINE`, `RADIO`, `USB`, or `NONE` when an input module makes the sound
  itself (the library). `jim_input_route(input, JIM_ROUTE_LINE)` asks for one; anything else is refused. An input
  module asks for its route at `init` and when its page is shown (`JIM_EVENT_SHOWN`).
- `state->gain_half_db` is the gain asked for, -48 to +80 (-24 to +40 dB), and `state->gain_applied` what the
  hardware gave. `jim_input_gain` keeps a value within the range.
- `state->monitor` is 1 while the input is heard (the mic key), and so recorded by the tape.
  `jim_input_monitor(input, 1)` asks.
- `state->cable` is 1 with a cable in the input jack (0 where the platform can't tell).
- `state->peak` is the input channel's level, 0 to 32767 (full scale): each 64 frames' peak, falling to a third in
  0.2 s. The core measures it before monitoring, so it moves with monitoring off. It has no change signal: a page
  showing it says `animating`.
- `jim_input_take(input, id)` offers a sample (`jim_sample_entry.id`, from `config->samples`) to the sample-based
  instrument on screen: the core reads it from storage and loads it. The library's orange click.
- In `process()` and `handle_event()` `route`, `monitor` and the gains hold still and agree: the core publishes them
  before each chunk. A request lands before the next chunk; the platform's part (the input switched, the gain set)
  follows in the main loop.
- The mic, line, USB and radio inputs, the library and both samplers are built on it.

**`output`** (Open): what the unit's sound goes out through, and how loud it is. Read only.

```c
s->output = config->output;                             /* in init */
const uint32_t level = s->output ? s->output->state->peak : 0;   /* the master's, 0-32767 */
```

- `state->speaker` is 1 while the built-in speaker plays; `state->cable` is 1 with a cable in the output jack (the
  core turns the speaker off then).
- `state->usb_input` is 1 when a computer hears the input over USB audio and not the master (the setting "usb out").
- `state->volume` is the volume knob, 0 (down) to 1000 (up), or -1 on a platform that reads none. What the knob does
  to the sound is the platform's: the core's sound is the same at any position.
- `state->peak` is the master's level, 0 to 32767: what leaves the core (after the master's effects, the click and
  the recorder, before the volume knob), each 64 frames' peak, falling to a third in 0.2 s. The core starts measuring
  when the first module is given this service.
- `state->load` is the audio path's share of its time over the last second, per mille (the bottom bar's meter), or -1
  where the platform can't measure it.
- `peak` and `load` have no change signal: a page showing them says `animating`.
- `modules/status` shows all of it.

## Drawing

The core draws a module's page in one of two ways (docs/plans/ui-kit.md, "Blocks").

- **Without `draw()`**, the page is the UI kit's blocks, one for each encoder. You can add two things:
  - `visual(state, canvas, x0, y0, x1, y1)` draws a picture in the top half.
  - `show(state, param, text, max)` gives a value in words ("c5", "x1.0", "1/4") and where its gauge stands, from 0 to
    1000. Return -2 to show the value the host's way.
  - The help is built from your parameters' names, taps and `key_help`. Your `help` lines are notes on anything else.
- **With `draw(state, canvas)`**, the whole screen is yours, once a frame, in screen coordinates.

In both cases:
- The canvas is lent. Draw on it only through `jim/gfx.h`, `jim/path.h` and `jim/ui.h`, and never touch
  `canvas->pixels`.
  - The core may record the calls and play them later, or check them first when you are isolated.
  - A picture you keep goes on screen with `jim_image`.
- These callbacks run in the main loop, never on the audio path, and only read the state. Mark them `JIM_COLD`.
- A screen that moves by itself says so with `animating`.
- Work too heavy for a frame (an FFT) goes in `idle()`, in `config->idle_scratch`.

The style and the budget are [docs/drawing.md](drawing.md)'s: line widths, the encoders' colours, motion, and under
about 15 ms a frame. Read it before your first screen.

## Testing

- `tests/test_*.c` are your tests. They include `support/test.h`, which gives the runner (`RUN`), `CHECK` and
  `CHECK_EQ_I`, golden hashes and the 64-bit references.
- `jimos-module test DIR` builds each one on this computer with your sources and the SDK's host libraries, then runs it.
- An audio module has at least two tests (AGENTS.md, "Adding an engine"):
  - a golden hash of a rendered passage, changed only on purpose;
  - block-size invariance: the same sound in blocks of any size (1, 49 and 64 frames in the scaffold). Split the
    blocks at an event's frame.
- The screen is tested in the simulator:
  - a session (`tests/ui/*.jss`) drives keys and encoders and compares the screen with a golden;
  - `./jimos screenshot out.png --do "..."` shows you a frame;
  - `./jimos record out.mp4 --do "..."` makes a video with the sound.

In a JimOS tree, `modules/<dir>/CMakeLists.txt` adds the tests with `jim_module_test`, labelled `module:<dir>`. They
run on the host with `ctest --preset host`, and for the Blackfin in its instruction simulator (`./jimos module test
modules/<dir> --device`; `SHARDS_BFIN K` splits a long one).

A test that needs another module, or the OS's runtime and scenarios (drive's tests render through gears), builds only
in the tree.

## The rules

These are checked by the build, by `mkjmod`, or on the unit:

- **Fixed point, no floating point.** The Blackfin has no FPU. `float` and `double` become library calls the export
  table doesn't have.
  - Use `q31` and `q15` through `jim/dsp/fixed.h`.
  - Avoid 64-bit multiplies in the audio path: they become `__muldi3` calls.
  - Divide in the main loop, not per sample (division is a library call).
- **No heap.** There is no `malloc`. A module owns no memory:
  - the descriptor's `state_size` and `bulk_size` are all it has, given at `init`;
  - your globals are read-only (`const`);
  - `bulk` is in SDRAM, so read it in bursts (`jim/dsp/ring.h`).
- **Freestanding C17.** Only `stdint.h`, `stddef.h`, `stdbool.h`, `limits.h` and `stdalign.h`, plus the published headers.
- **Only exports.** `mkjmod` links your objects against the export table alone. A name outside it fails the build with
  its name. No hardware: a read or write of a memory-mapped register fails the build.
- **`JIM_COLD`** on everything off the audio path: `init`, drawing, `show`, help, menus. Audio first: `process()` must
  never be late.
- **The stack.** `mkjmod` measures each callback's deepest stack from the compiler's own figures. It refuses a file
  over the limits in `jim/modfile.h`'s `JIM_MODFILE_STACKS`: `process` 400 bytes, `handle_event` 276, `init` 136,
  `draw` 1288, `visual` 1204, `idle` 1060, `show` 152, most others 128.
  - Keep big arrays in your state, not on the stack.
  - A call through a pointer `mkjmod` can't follow is counted from the SDK's `lib/stacks.json` (the services by name),
    or from a `stack_calls.json` in your folder (`calls`, `unreached`, `recursion`, as `tools/stack_calls.json` in the
    tree).
- **Events you don't know are ignored**, and every callback returns quickly. Isolated, a callback that overruns its
  time budget is stopped.

## Isolated or privileged

A module file runs **isolated** unless the owner granted it **privileges** ([ADR 0019](adr/0019-module-isolation.md),
SAFETY.md S10).

**Isolated**, each callback runs in the processor's user mode:
- It writes only its own memory: its states and bulk, from the isolation arena, and what the call hands it. States
  go in a 4 KB page if four places' fit, else a 1 MB page (six of those at once); bulk as asked, up to 4 MB (E235).
- It reaches no hardware, and it has a time budget.
- One that faults or overruns is stopped and unloaded, named on screen, and the rest plays on.
- It has the whole UI kit: `draw()` and `visual()` run the kit's own code in user mode, into a list in its draw
  window, which the core checks before it joins the frame (E234). The worst a bad module can draw is anything inside
  its own area, for a frame.
- Its `post()` requests and log lines are taken after the call.
- On the unit, an isolated call costs about 630-1000 cycles to get in and out; a drawing call about 4 000 more, plus
  the list's check (a heavy page about 20 % over privileged: E236). chef, isolated or privileged, costs the same per
  mille (E224).

**Privileged**, a module runs exactly as JimOS's own code: direct calls, memory by role.

- Your manifest may ask with `"privileged": true`. That's a request; the owner decides.
- The owner grants privileges in one of three ways:
  - `./jimos module install FILE --privileged`;
  - `./jimos module grant ID`;
  - a yes on the unit the first time a module asking for them loads (orange: grant them; blue, any other key, or no
    answer: isolated).
- `./jimos module revoke ID` takes them back.
- A grant is bound to the file's CRC-32, so a new build of the module runs isolated until it is granted again. The
  grants are kept in the storage's `system/privileged`.
- JimOS's default set ships granted (the seeder grants each file it writes).
- While developing, `./jimos module push MODULE --privileged` runs the pushed copy privileged: the owner's grant for
  that copy alone, said in the log, never stored; power-off or the next push forgets it (E237).
- What an isolated module can't (yet) do:
  - be a tape, a mixer, a recorder or a utility;
  - have the tracks, album or live-load flags.

  The loader refuses such a module, saying it needs privileges and why. Every export works isolated.
- Isolated, `config->idle_scratch`, `audio_scratch` and `samples` are null: use your state and bulk.
- `./jimos module list --target device` says which module runs how. `./jimos module info X.jmod --target device` says
  whether a file asks for privileges and whether the unit granted them.

## JimOS's own modules: the tree's `modules/`

Every module JimOS ships is one folder under `modules/`, laid out as any author's would be:

```
modules/<dir>/
  module.json                 the manifest
  CMakeLists.txt              its library, jim_engine_<dir>, and its tests (jim_module_test)
  include/jim/engines/<dir>.h its public header: extern const jim_module jim_engine_<dir>;
  <dir>.c, screen.c, ...      its sources; private headers beside them
  tests/test_<name>.c         its tests
```

`<dir>` is a C identifier (`input_mic`). The id (`org.jimos.input.mic`) needn't match it.

```sh
./jimos module list                      # every module: id, version, kind, ABI, in the default set (--json)
./jimos module info gears                # its manifest and computed fields (a folder, a folder name or an id; --json)
./jimos module test modules/gears        # exactly its tests on the host (--device: in the Blackfin simulator too)
./jimos module check modules/gears       # module.json against the descriptor, its layering, its tests (--device)
./jimos module build modules/gears       # its library for both targets, check, the stack, then the module file
```

`build` writes `build/modules/<id>-<version>.manifest.json` and `.descriptor.json`, then the `.jmod` with
`tools/mkjmod.py`. `scripts/check.sh` checks every folder's `module.json` against its compiled descriptor
(`tools/check_modules.py`). It also builds a scaffolded synth and effect with the SDK, outside the tree
(`jimos sdk check`). The ctest `test_module_scaffold` plays both in the simulator.

The default set (`JIM_DEFAULT_MODULES` in the root CMakeLists.txt) ships in the firmware package as a payload:
- It is seeded into the folder on the first start of each new set.
- A module the owner removed is never written back, and one the owner replaced is kept (ADR 0018, section 5).
- `jimos-os-empty` is the image with no payload: it starts with no modules, saying so.
- In the simulator, the modules are host libraries in the same `.jmod` wrapping, seeded the same way
  (`jimos-sim --seed none` starts it empty).

To add one to the tree:
1. Make `modules/<dir>/` (a folder from `jimos module new` moves in as it is).
2. Add `add_subdirectory(modules/<dir>)` to the root `CMakeLists.txt`. If it ships in the default set, also add its
   folder name to `JIM_DEFAULT_MODULES` there.
3. Its library links only `jim_engine_api`, `jim_dsp` and, to draw, `jim_gfx` and `jim_ui` (`tools/check_layers.py`).
4. Run `./jimos module check modules/<dir>`, then add a benchmark entry in `bench/` for an audio module.

The rest (memory by role, motion, the L1 budget) is in AGENTS.md's "Adding an engine".
