# ADR 0003: 44.1 kHz, Q31 stereo, events at exact frames

**Status:** accepted, 2026-11-28

## Context

The codec runs at 44.1 kHz. TE's stock engines render at 88.2 kHz into 16-bit
buses, which doubles voice cost and limits headroom.

## Decision

- Engines render at 44.1 kHz. Band-limited techniques (polyBLEP, mipmapped
  tables) replace oversampling; only nonlinear stages oversample locally.
- Internal buses are Q31 stereo; 16-bit appears only at the codec.
- The host delivers events at exact frames by splitting blocks; engines never
  see event timestamps.
- The device block size is 32 frames (0.73 ms); engines must accept any size up
  to `max_frames`.

## Consequences

- Aliasing quality must be measured, not assumed (M1 quality harness).
- Block-size invariance is a test, so latency can be tuned later without changing sound.
