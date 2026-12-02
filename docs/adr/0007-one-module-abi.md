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

- **One ABI for every kind** (`jim/module.h`, `JIM_MODULE_ABI_VERSION` 2).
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
      - names are required (the owner, 2026-12-01): the host refuses a module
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
  in `engines/`. A synth module is still an engine, and their descriptors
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
