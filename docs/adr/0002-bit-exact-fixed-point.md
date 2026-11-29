# ADR 0002: Bit-exact fixed point, designed for the Blackfin

**Status:** accepted, 2026-11-28

## Context

The BF524 has no FPU. It has two 16x16 multipliers with 40-bit accumulators.
We want to develop on a Mac and trust that the device sounds identical.

## Decision

- Signals and state are Q31 (`int32_t`). Coefficients and parameters are Q15 (`int16_t`).
- Every operation in `jim/dsp/fixed.h` has exactly specified rounding and saturation.
- No 64-bit arithmetic in DSP code: on Blackfin, a 64-bit multiply is a call to
  `__muldi3` (measured, E5). Operations are built from 16x16 products.
- Golden tests hash the output and must pass on host and in the Blackfin simulator.

## Consequences

- Any change to sound is visible as a golden hash change and must be explained.
- Platform-specific fast paths (intrinsics, assembly) are allowed only if test
  vectors prove they match the portable definition bit for bit.
