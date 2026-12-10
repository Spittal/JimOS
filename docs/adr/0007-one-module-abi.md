# ADR 0007: One module ABI for every kind; the core draws a default screen

**Status:** accepted, 2026-12-01 (the owner's choices, M4.1)

## Context

M4 adds module kinds beyond the synth: effects, input, tape, recorder,
sequencer, modulators. The engine ABI (v1, `jim/engine.h`) served one kind,
an instrument rendering into stereo buffers. Each new kind could get its own
contract, or every kind could share one.

Screens have the same question: does the core draw a module's screen from
what it declares, or does the module draw it?

## Decision

- **One ABI for every kind** (`jim/module.h`, `JIM_MODULE_ABI_VERSION` 2; 3 adds `idle`, 4 adds `listed`,
  below).
  - A module is a `jim_module` descriptor:
    - its kind;
    - a stable reverse-DNS id and a name;
    - its state's size and alignment (the host still owns all memory);
    - **its controls** (the owner, 2026-12-01: shift layers and taps are part of
      the contract):
      - eight parameters, each with a name of at most 12 characters and an
        initial value: 0–3 the encoders turned, 4–7 the same with shift
        held;
      - eight taps, each with a name: 0–3 the encoders pressed, 4–7 with
        shift. A tap arrives as a `JIM_EVENT_TAP` event;
      - names were required (the owner, 2026-12-01; replaced by ADR 0020, section 4: a control without a name is
        unused): the host refuses a module
        whose four encoder parameters aren't all named, or whose name or any
        named control is over 12 characters, and logs why;
      - an unnamed shift parameter or tap is unused, and the host sends nothing
        for it. While shift is held, the encoders reach the shift layer only
        if the module has one;
    - up to four help lines;
    - `init`, `handle_event` and `process`;
    - an optional `draw`.
  - **`process(state, in_left, in_right, out_left, out_right, frames)`**
    replaces v1's `render`:
    - a synth ignores its input;
    - an effect transforms it;
    - an input or a recorder reads it;
    - the input may be null when the slot has none.

    Input and output may be the same buffers: in place is allowed, so a
    module reads each frame before writing it.
  - The timing contract is unchanged:
    - at most `max_frames` a call;
    - events between calls, at their frame;
    - Q31 stereo at 44.1 kHz;
    - the output is overwritten;
    - no allocation, no blocking, no hardware.
  - Any module fits any slot that accepts its kind. Push, reload, meters and
    tests are written once.
- **Screens.** The core draws a standard screen from the declared
  parameters: the encoder bars, names and help. A module that wants its own
  look supplies `draw`, which gets its state (read only) and a canvas, and
  draws with the UI kit. Most modules need no drawing code.
- **Names.** The ABI's layer stays `core/engine`, and the synth modules stay
  in `modules/`. A synth module is still an engine, and their descriptors
  keep their names (`jim_engine_sub`). `jim/engine.h` is gone: its contents
  moved to `jim/module.h`.

## Consequences

- `sub` and `sine` port with their golden hashes unchanged: `process` with
  the input ignored is the old `render`.
- `draw` takes a forward-declared canvas, so the ABI's header pulls in no
  drawing code. A module that draws links the UI kit, and
  `tools/check_layers.py` allows that only for modules (M4.2).
- A module built for ABI v1 is refused at load time, not guessed at, as
  before.

## Amendment: ABI 3, `idle` (2026-12-02, the owner's choice, E97)

**Context.** The EQ's spectrum analyser needs an FFT once a frame. Neither existing callback can run it:
- `process` is the audio path, so an FFT there spends audio time on a picture;
- `draw` gets read-only state and is called once per 20-row strip (E89), about 8 times a frame;
- the main loop's stack is 4 KB (`op1.ld`), too small for FFT scratch.

**Decision.** An optional `void (*idle)(void *state)`:
- **When:** the host calls it from the main loop, once before each frame of the module's screen is drawn.
- **State:** writable.
- **Concurrency:** `process` may interrupt it, so the two share state the way a ring buffer does (`process`
  writes, `idle` reads behind it).
- **Other options considered:**
  - a core spectrum service, which taps any slot. More general, but it is host work with no effect slots yet;
    it can still come later, built on the same FFT;
  - spreading each FFT across audio blocks, which costs audio time for a picture.

`JIM_MODULE_ABI_VERSION` is 3. Existing modules only recompile: `idle` is the last member, and every descriptor
uses designated initialisers.

## Amendment: ABI 4, `listed` (2026-12-02, the owner's choice, E100)

**Context.** The effects list (ADR 0008, the owner's redesign) shows a
channel's effects in order. On each effect's row the owner wanted its dry/wet
under the white encoder. He chose not to have the host mix dry and wet itself:
the module decides what the list shows. "99% of the time it should be a dry
wet", but a module may show any parameter, or none, and the green encoder is
free for a second.

**Decision** (revised the same day by the owner, before any release:
listed controls on every encoder but blue, shown as bars). `jim_module`
gains `uint8_t listed[3]`:
- one entry per encoder other than blue, which scrolls the list: `[0]`
  green, `[1]` white, `[2]` orange;
- each is a parameter's number + 1, or 0 for none, so a descriptor that sets
  nothing lists nothing;
- the list draws each as a small bar in its encoder's colour, filled to its
  value, and that encoder turns it;
- help on the row names each bar and the encoder that turns it.

`JIM_MODULE_ABI_VERSION` is 4. The drive and the EQ list only their mix, on
orange (the owner).

## Amendment: `help` lines are notes (2026-12-02, the owner's help audit, E100)

Help shows a module's controls as icons, left to right by encoder, built by
the host from its declared parameters and taps (docs/plans/ui-kit.md). A
module's `help` lines therefore no longer describe its encoders. They are
notes on anything else: which keys do what, or what a range means. Every
module's lines were rewritten that way: the tape keeps its number keys, the
EQ its range, the drumsynth its choke; sub and sine have none. No ABI change.

## Amendment: `idle_scratch` (2026-12-02, E101)

`jim_module_config` gains `idle_scratch` and `idle_scratch_bytes`.
- **What it is:** fast memory a module may use only inside `idle()`. It is
  shared, its contents aren't kept from one call to the next, and it is null
  if the host has none. On the unit it is the screen's strip buffer.
- **Why:** the EQ's analyser ran its FFTs on bulk memory (SDRAM), and the
  burst of uncached accesses starved the panel's video DMA: the picture
  shifted (E101).
- **The rule:** heavy main-loop work goes in the scratch; bulk is for
  storage, touched a little at a time.
- **No ABI version change:** the config is the host's to fill, and a module
  that ignores the fields is unaffected.

## Amendment: ABI 5, `key_help` (2026-12-02, the owner's help review, E104)

Help shows every button as an icon (the owner: "never T3"). A module that takes keys (`keys`) says what each does in
`key_help`: a list of `{ key, text, shifted }` (a `jim_module_key`, a word or two, its shift variant), ending at an
entry with neither text. The host draws each as the key's icon and its words, in the module's order after the
encoders; the T keys go in a row along the bottom of help, as they sit below the screen. `help` lines stay notes on
anything else.

`listed` moves one encoder left in the same version (the owner, 2026-12-02: orange scrolls every list, since the hand
rests there while playing): `[0]` blue, `[1]` green, `[2]` white. A control listed on orange before is on white now
(the drive's and the EQ's mix, slot 2, unchanged). Version 5; a module built for 4 is refused, as always.

## Amendment: ABI 6 (2026-12-02)

ADR 0009 is ABI 6, the M5 contract, frozen: new kinds, flags, state save and load, factory presets, choices, the
clock, audio scratch, tracks, the sample library, page controls, background work. Read it with this one.

## Amendment: the ABI back to 1, until JimOS 1.0.0 (2026-12-09, E233)

The owner: "This is beta internal only software no need for versioning yet. When we hit 1.0.0 we'll start versioning
the ABI."

- `JIM_MODULE_ABI_VERSION` is **1**, and stays 1 until JimOS 1.0.0. The contract (what ADR 0009, ADR 0012 and the
  amendments above added) is unchanged by the reset; only the number is. Every `module.json` says `"abi": 1`.
- **The rule until 1.0.0: a module is built for the JimOS it runs on.** The contract may change under the same number,
  so a module is rebuilt with the OS (the default set always is). The loader refuses, with the reason on screen and in
  the log, a module file whose ABI number differs ("built for another JimOS (its module ABI): rebuild it"), and one
  that calls a name the core's export table doesn't have ("it calls something the core doesn't give modules"): a
  module file links against the export table by name at load time (ADR 0018), which is the cheap check that it was
  built against this core's. A finer check (a hash of the export table and the descriptor's layout in the header) needs
  a new file format; it waits for 1.0.0, when versioning starts.
- `module.h` describes what each field is and does, without its history (which ABI or amendment added it); the
  history is in this ADR, ADR 0009 and the experiment log.
