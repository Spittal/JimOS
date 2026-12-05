# Memory on the unit

What lives where, why, and how much room is left. The policy: [ADR 0013](adr/0013-memory-by-role.md). `check.sh`
prints the L1 banks' room after every build (`tools/check_l1.py`) and fails when one has under 256 bytes free.

## The kinds

| | What | Size | Speed |
|---|---|---|---|
| L1 code | instructions the audio path runs | 48 KB | one cycle |
| L1 data | banks A, A2, B, B2 | 4 x 16 KB | one cycle, about ten times SDRAM |
| SDRAM | everything else; modules' big memory | 64 MB | slow, shared with the screen's video DMA (E103) |
| NAND | storage: files ([ADR 0011](adr/0011-jimos-owns-the-storage.md)) | 512 MB | not memory |

## L1 (2026-12-05, E144)

| Bank | Holds | Free |
|---|---|---|
| code | the core's audio path, interrupts, DSP kernels (no module's code: all of it runs from SDRAM) | 31.1 KB |
| A | `.data`, `.bss`: audio rings (4 KB), audio scratch (1 KB), diagnostics, **fast region A (6 KB)** | 1.0 KB |
| A2 | **fast region A2 (4 KB)**; the core's state: the UI kit's record (5.5 KB, E63: must be L1), the graph, the queue, the shell | 0.4 KB |
| B | the DSP tables (sine, filter, notes, FFT), the font, audio buffers, **fast region B (5 KB)** | 0.7 KB |
| B2 | the screen's strip buffer | 0.4 KB |

The fast regions (15 KB) are module memory, given to the core by the platform:

| Share | Bytes | For |
|---|---|---|
| multitrack | 5568 | the tape (5556) |
| synth's source | 1376 | sub (1352), sampler (800), sine (636) |
| drum's source | 1120 | drumsynth (1096), drumsampler (1076) |
| mixer | 768 | mixer (748) |
| shared | about 6.4 KB | the tape's tracks for the mixer (2 KB), then effects, sequencers, modulators, the clock, the recorder |

## Big memory (SDRAM)

| Region | Size | Holds |
|---|---|---|
| below the code | 31 MB | the multitrack's share (the tape asks 40 MB, gets 31: about 45 s of eight tracks) |
| `.slow` | 16.4 MB | the album's share (6 MB); shared: samplers (1 MB), drum samplers (2 MB), the library (2 MB), delays, reverbs |
| `.slow`'s top | 4.5 MB | the storage's index and write queue (ADR 0011) |

## Rules for modules

- Ask for what you need (`state_size`, `bulk_size`); you may get less big memory than you ask.
- No pointers into your own state: the core may move it between `process()` calls (ADR 0013).
- Your `load()` gets its saved state 8-byte aligned (E143).
- Heavy main-loop work goes in `config->idle_scratch` (E101).

## Moving something out of L1

The bank's free bytes are the budget. Before adding to a bank under 1 KB free, move something out: main-loop-only data
goes to SDRAM (`MAIN_LOOP_DATA`, cleared at use: SDRAM isn't zeroed at start), and measure the audio path on the unit.
