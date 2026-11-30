# ADR 0006: The core reaches hardware only through jim/hal.h; the simulator runs the same core

**Status:** accepted, 2026-11-30

## Context

The owner wants about 99% of JimOS to be built and tested without hardware,
by people who mostly work with AI coding agents (docs/plans/
developer-experience.md). For that, the core needs one boundary, with the
device and the simulator on either side of it.

## Decision

- **The core is portable.**
  - `core/gfx` (drawing), `core/hal` (the hardware layer's interface and the
    control names), `core/ui` (the UI kit) and `core/os` (the core) are
    portable C, like `core/dsp`.
  - The core calls out only through `jim/hal.h` (`jim_hal_present`,
    `jim_hal_log`; more as M3 lands).
  - Platforms call in only through `jim/os.h` (start, input events, ticks
    with the time).
  - `tools/check_layers.py` enforces both directions.
- **Each platform implements `jim/hal.h`.**
  - `platform/sim` (`jimos-sim`) runs headless, with a virtual clock.
  - `platform/op1` (`src/hal_op1.c`, image `jimos-os`) runs on the unit.
- **The guarded drivers stay behind the boundary.** The guarded I²C driver,
  the panel script and any NAND code stay in `platform/op1`, so nothing above
  the HAL can reach them (SAFETY.md S3, S4, S8).
- **On the device, the core's state lives in SDRAM** (`.sdram_bss`, zeroed
  at start). L1 stays for audio (system-budget.md).
- **What the screen shows is data.** Every UI kit widget records its name,
  value and bounds, which `jimos ui` and the simulator's `expect ui` read.

## Consequences

- The same session script tests the shell in the simulator and, once inputs
  can be injected, in op1emu and on the device.
- The goldens are the simulator's own PNGs, uncompressed so that they are
  exact and need no zlib. That makes them about 150 KB each. If they grow in
  number, they get compressed.
