# M1: One synth engine, proving the performance approach

## Goal

Build one real instrument, measure it, and show that JimOS's approach delivers
markedly more voice per cycle than TE's stock engines, without sounding worse.

M1 is "synth engine only": no boot, no UI, no tape. It runs on the Mac (to hear
it), in the Blackfin simulator (to prove bits and count cycles), and on hardware
only for measurement, via a zero-risk path (M1.6).

## The thesis being tested

The OP-1's real performance gains are in DSP design, not OS overhead:

1. **44.1 kHz with band-limited oscillators** instead of rendering every voice at 88.2 kHz.
2. **Blackfin-native fixed point:** 16x16 multiplies, no library calls, saturation for free.
3. **Control-rate modulation:** envelopes and LFOs once per block, interpolated.
4. **L1 placement:** hot code and voice state in on-chip memory.

If the thesis holds, a full subtractive voice costs about 200–250 cycles per
sample, and 16 voices fit in about half the CPU. If it fails, we learn that
before building an OS around it.

## Starting line (done)

| Piece | State |
|---|---|
| Engine ABI, runner, scenarios | done |
| Host renderer (WAV) | done |
| Bit-exact host and Blackfin, golden tests | done (E4) |
| Simulator cycle benchmark | done (E5) |
| Baseline: naive sine voice | **79 cycles/sample/voice** |
| M1.1 fast primitives | done (E7): **14.4** sustain, 29.0 attack; golden hash unchanged |
| M1.3 engine, first version | `modules/sub` (E9): 151.7 cycles/sample/voice stereo, 16 voices 26.7% (simulator); missing: ladder, sub oscillator, noise, voice cost per mode |
| Oscillator quality | E8: polyBLEP at 1x beats naive 2x by ~40 dB below 5 kHz; 2-point misses −60 dB above 5 kHz, 4-point (float reference) meets it to 10 kHz |
| M1.6 hardware correlation | done (E11, Opus 2 plugin): compiled code within 1% of the simulator; 16 sub voices 26.8% of the CPU on the device (warm), 29.8% inside TE; sine kernel 1.18x (stall, to fix) |
| 4-point polyBLEP | E13: in fixed point, −62 to −67 dB below 10 kHz, +6.5% voice cost (+18.6% high notes), 1.4–6 dB duller top end; engine default undecided |
| Sine kernel stall | E12 prepared: three schedules to time on the device |
| Whole-system view | [system-budget.md](system-budget.md): scheduling, memory, display pipeline (E10) |

## Work

### M1.1 Fast primitives

Make the DSP core fast without losing bit-exactness.

- Hot kernels become `static inline` in public headers, so engines inline them
  (today `jim_sine_at` is a call per sample).
- Block APIs: process N samples per call, so loops become Blackfin hardware
  loops with no per-sample branching.
- Branchless saturation. Blackfin fast paths (GCC builtins such as
  `__builtin_bfin_add_fr1x32` and the `mult_fr` family) sit behind the same
  functions, and test vectors prove they match the portable definitions bit
  for bit, in the simulator.
- **Exit:** the sine voice costs **≤ 15 cycles/sample** (from 79), with the golden
  hash unchanged (or changed once, deliberately, with a reason).

### M1.2 Memory placement

- `JIM_HOT` and `JIM_FAST_DATA` section macros; `sim.ld` and, later, the device
  linker script place them in L1 instruction and data memory.
- L1 instruction SRAM cannot be loaded or stored by the core (a data access
  faults; op1-sdk hung a device this way). Code reaches it only through the boot
  loader or memory DMA / DTEST: see [l1-memory.md](../hardware/l1-memory.md).
- `tools/l1_report.py` reads the link map and reports L1 use per module.
- CI fails if L1 use exceeds its budget. Starting budgets, to refine: engine
  code ≤ 16 KB and engine state ≤ 16 KB.
- **Exit:** the M1 engine's hot code and 16-voice state fit the budget.

### M1.3 The engine

A two-oscillator subtractive synth: worth playing, and representative of real cost.

- Two polyBLEP oscillators (saw, pulse with PWM), a sub oscillator and noise.
- A Q31 state-variable filter (low-pass, band-pass, high-pass), and a saturating
  ladder variant oversampled 2× locally (the only oversampled stage).
- Amp and filter ADSR envelopes, plus an LFO, all at control rate (once per
  32-frame block), linearly interpolated per sample.
- 16 voices, stealing the oldest; voice cost measured individually.
- Four parameters on the encoders: a starting map is cutoff, resonance,
  envelope amount and oscillator detune/shape. Deeper parameters are left to
  pages, which the UI work after M1 can expose.
- **Exit:** budget figures below met; quality figures below met.

### M1.4 Quality harness (host)

Numbers, not ears alone. `tools/quality.py` analyses host renders:

| Measure | Method | Target |
|---|---|---|
| Aliasing | saw sweep to C7: energy at non-harmonic bins | ≤ −60 dB below fundamental up to C6 |
| Noise floor | silence and a quiet sustained note | ≤ −90 dBFS |
| Zipper noise | fast cutoff sweep: control-rate steps vs per-sample reference | inaudible: steps ≤ −80 dB |
| DC and clipping | every scenario | no DC offset > −60 dBFS, no unintended clipping |

Reference renders at 88.2 kHz in floating point (host only) show what we trade.

### M1.5 Performance gate in CI

- The benchmark writes `bench/results.json` (cycles per block per scenario).
- `bench/budget.json` holds the limits; CI fails on overrun or on a regression
  of more than 5% against the committed baseline.

### M1.6 Hardware correlation

The simulator ignores cache and SDRAM latency and pipeline stalls, so its
cycles are an estimate, not a bound (docs/architecture.md). We need one real
measurement before trusting the thesis:

- **Option A, zero flash risk:** wrap the engine's render kernel as an Opus 2
  plugin and time it on the device with the `CYCLES` register (the same C code;
  Opus is only the host). Requires Opus 2 on the test unit.
- **Option B:** wait for M2's own image (needs E6 first).
- **Option C:** build the kernel into an op1-sdk feature image and time it with
  its `cpuinfo` tool (`CYCLES` is already enabled by TE's firmware). This
  flashes a patched stock image through TE-BOOT's upload mode; TE-BOOT itself is
  untouched and the stock image restores it. The owner decides; never automated
  from this repository (SAFETY.md S5).

Reference points from op1-sdk's device measurements (R246, 2026-11-14,
[performance.md](https://github.com/BertBrandstifter/op1-sdk/blob/main/docs/performance.md)):
a 64-frame block is about 580K cycles at 400 MHz; TE alone (idle synth screen)
uses about 10%; a typical stock engine adds 15–20%, dsynth about 50%; op1-sdk's
own engines 10–19%. TE's voices render 128 samples at 88.2 kHz per block, and
its decimator removes only 22–44 kHz.

**Exit:** the hardware-to-simulator cycle ratio is known for this kernel, and
budgets are restated in hardware terms.

### M1.7 Play it on the Mac

`platform/host` gains a live mode: CoreAudio output plus MIDI input (the OP-1
itself works as a USB MIDI keyboard), so the engine can be played and tuned by
ear. Hot-reloading the engine as a `.dylib` is the stretch goal here, and core
to M2's developer experience.

## M1 exit criteria

| Criterion | Target |
|---|---|
| Full voice cost (simulator) | ≤ 250 cycles/sample |
| 16 voices (simulator) | ≤ 50% of the 44.1 kHz budget |
| 16 voices (hardware-corrected, M1.6) | ≤ 65% (measured: 26.8% mean, 35% worst block) |
| Quality | all M1.4 targets met |
| Bit-exact | golden hashes identical on host and simulator |
| L1 | within budget (M1.2) |
| Safety | `scripts/check.sh --device` green |

## Not in M1

Booting on hardware (M2, starts with E6), display and UI, effects, sequencers,
tape, plugin loading at runtime, storage.

## Risks

| Risk | Mitigation |
|---|---|
| Hardware cycles much worse than simulator | M1.6 early; keep data streams in L1, prefetch with DMA |
| polyBLEP at 44.1 kHz sounds worse than stock at 88.2 kHz | M1.4 numbers plus blind listening against reference renders |
| Blackfin intrinsics don't match portable semantics | test vectors in the simulator; fall back to portable C where they differ |
| GCC code quality on bfin is poor for hot loops | inspect disassembly in CI artefacts; hand-written assembly for the hottest one or two kernels only |
