# Architecture

## Principles

1. **High cohesion, low coupling.** Each module does one thing and depends only on
   the modules below it. `tools/check_layers.py` enforces the rules below on every
   `#include`.
2. **Same code, every target.** Everything below `platform/` is portable,
   freestanding C17: no libc beyond `<stdint.h>`-class headers, no heap, no
   floating point. It builds unchanged for the Mac and for the Blackfin.
3. **Bits, not vibes.** Fixed-point semantics are exactly specified, so host and
   device output is bit-identical. Golden tests prove it on both.
4. **Measure, then optimise.** Every performance claim has a benchmark behind it.
5. **Safety is code.** See [SAFETY.md](../SAFETY.md).

## Layers

```
            platform/host      platform/bfin-sim      platform/op1 (M2)
                  \                   |                    /
                   +------- tests, bench, tools ----------+
                                     |
        engines/*            core/runtime           scenarios
            \                    |                     /
             +-------------- core/engine --------------+
                                 |
                             core/dsp
```

| Module | Responsibility | May include |
|---|---|---|
| `core/dsp` | Fixed-point types and operations, oscillators, tables | itself |
| `core/engine` | The engine ABI: descriptor, events, parameters | dsp |
| `core/runtime` | The runner: applies events at exact frames, splits blocks | dsp, engine |
| `scenarios` | Named event timelines shared by renders, tests, benchmarks | dsp, engine |
| `engines/<name>` | One instrument each; never another engine | dsp, engine |
| `platform/*` | Everything target-specific | anything |

Portable modules may use only freestanding headers: `stdint.h`, `stddef.h`,
`stdbool.h`, `limits.h`, `stdalign.h`, `stdnoreturn.h`.

## The engine contract

`core/engine/include/jim/engine.h` is the most important file in the project.
Its key properties:

- **Engines own no memory.** They declare `state_size` and `state_align`; the host
  places the state (in L1 when it fits) and zeroes it.
- **The host owns time.** The runner splits render calls so every event lands on
  its exact frame. Engines only ever see event, render, event, render. A test
  proves output is identical for any block size.
- **Q31 stereo, 44.1 kHz.** render() overwrites its outputs.
- **Four parameters**, one per encoder, Q15 from 0 to `Q15_MAX`.
- **Versioned.** A mismatched `abi_version` is refused, never guessed at.

## Test tiers

| Tier | Runs | Proves | Speed |
|---|---|---|---|
| Host | native tests, WAV renders | logic, sound, golden output | instant |
| Blackfin simulator | the same tests via `bfin-elf-run` | bit-exactness on the real ISA; cycle estimates (see below) | seconds |
| op1emu | boot images through the real TE-BOOT | boot path, peripherals, I²C behaviour | minutes |
| Hardware | the device | the truth: cache and SDRAM timing, analogue audio | rare, gated by SAFETY.md |

### What simulator cycle counts mean

`bfin-elf-run` charges one cycle per instruction or parallel bundle, plus
fixed costs for taken branches, calls and multi-register push/pop
(`interp_insn_bfin` in GDB's `sim/bfin/bfin-sim.c`). It models no pipeline
stalls (multi-cycle multiplies, a data register feeding an address register),
no cache and no SDRAM latency. So its counts are an **instruction-level
estimate**, not a bound in either direction. Code that runs from L1 with few
stalls comes close on hardware; anything else is slower. op1-sdk also reports
one engine measuring *faster* on the device than its simulator estimate,
unexplained. M1.6 measures the real ratio.

Practical consequence: simulator cycles reward fewer instructions and fewer
branches. Stall avoidance (scheduling loads early, keeping addresses in
pointer registers) is invisible here and is judged from the disassembly
until hardware numbers exist.

## Decisions

Recorded in [docs/adr](adr/): one decision per file, never rewritten; a newer
ADR supersedes an older one.
