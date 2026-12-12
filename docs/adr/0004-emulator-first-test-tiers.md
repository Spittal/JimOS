# ADR 0004: Emulator first, four test tiers

**Status:** accepted, 2026-11-28; the op1emu tier and the gate superseded by ADR 0021, 2026-12-12

## Context

Hardware is scarce and irreplaceable; iteration on it is slow and risky.

## Decision

Work moves through four tiers: host, Blackfin simulator (`bfin-elf-run`),
op1emu, hardware (see docs/architecture.md). Nothing reaches hardware without
passing the emulator gate (SAFETY.md, S5).

## Consequences

- Neither simulator models cache or SDRAM latency, so cycle counts are lower
  bounds. Hardware correlation is an explicit M1 task, not an assumption.
- op1emu is pinned and patched reproducibly (`scripts/bootstrap-emulator.sh`,
  `patches/op1emu/`). Patches we find generally useful are offered upstream.
