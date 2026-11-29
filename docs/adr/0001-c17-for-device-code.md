# ADR 0001: C17 for all device code

**Status:** accepted, 2026-11-28

## Context

The OP-1's Blackfin has no LLVM backend, so Rust, Zig and Swift are out natively.
GCC still supports `bfin-elf` (we build 14.2.0). Plugins need a stable binary
interface that any future toolchain can target.

## Decision

Everything that can run on the device is freestanding C17. Tools are Python 3.
No C++ for now.

## Consequences

- One ABI, simple enough to describe in a header: structs and function pointers.
- No exceptions, RTTI, templates or hidden allocation to police.
- We give up C++'s type-safe fixed-point wrappers. We revisit this if a
  restricted C++ subset clearly pays for itself, recorded in a new ADR.
