# Experiment log

Each experiment states its question, how to reproduce it, and what we saw.
Results that change a decision link to the ADR or plan they affected.

| ID | Question | Result |
|---|---|---|
| E1 | Does op1emu build and run on Apple Silicon? | Yes |
| E2 | Does the stock TE-BOOT run in op1emu? | Yes, menu in about 9 s |
| E3 | What does TE-BOOT write over I²C? | 69 distinct writes; seed allowlist |
| E4 | Is our fixed-point output bit-exact on Blackfin? | Yes, golden hash identical |
| E5 | What does a naive sine voice cost? | 79 cycles/sample/voice |
| E6 | Will TE-BOOT run a plaintext image we built? | Planned (M2) |
| E7 | Can the sine voice reach ≤ 15 cycles/sample, bit-exact? (M1.1) | Yes: 14.4 sustain, 29.0 attack; golden hash unchanged |
| E8 | Band-limit at 44.1 kHz, or oversample like the stock firmware? | polyBLEP at 1x beats naive at 2x by ~40 dB below 5 kHz; 4-point polyBLEP matches 2x below 10 kHz |
| E9 | What does a real subtractive voice cost, in stereo, and how many fit? | 151.7 cycles/sample/voice stereo, 136.0 mono; 29 voices in 50% (simulator) |
| E10 | What does drawing the screen cost? | Full 320x160 redraw ≈ 459K cycles: 3.4% CPU at 30 fps (simulator, L1 tiles) |

## E1: op1emu on macOS (2026-11-28)

`scripts/bootstrap-emulator.sh`: pinned commit `264957068266`, LLVM 15 from
Homebrew. Built on Apple Silicon; the upstream synthetic-LDR smoke test passes
(`ldr-smoke: ok`).

## E2: Stock TE-BOOT in the emulator (2026-11-28)

`scripts/emu-teboot.sh`, erased NAND in snapshot mode (nothing written),
synthetic OTP, COM held for 5 s of guest time. TE-BOOT v2.30 draws its full menu,
including the hidden shift options and a device id line, about 9 s after start.
This is our safe harness for anything TE-BOOT does.

## E3: TE-BOOT's I²C writes (2026-11-28)

Same run, with `patches/op1emu/0001-twi-bus-trace.patch` and
`OP1EMU_TWI_TRACE`. Result and interpretation: [i2c-bus.md](../hardware/i2c-bus.md).
`tools/twi_trace.py verify` confirms the allowlist covers every write. The run
is deterministic (`--deterministic`) and reproduces exactly.

## E4: Bit-exact on Blackfin (2026-11-28)

The same test sources built for host and for `bfin-elf` (GCC 14.2.0,
`-mcpu=bf524-any -O3`) and run in `bfin-elf-run`. The sine engine's 4-second
`chords` scenario hashes to `0x37a03779` on both. The block-size invariance test
(blocks of 7, 32 and 64 frames) also passes on both. On its first run it caught
a real bug: idle voices kept advancing phase by however long the block was.

## E5: Baseline cost of a naive sine voice (2026-11-28)

`bench/bench_engine.c`, 16 held voices, 32-frame blocks, simulator cycles:

- 40,874 cycles per block (mean), 41,204 (worst)
- **79 cycles per sample per voice**; 16 voices use 14% of the budget

The disassembly shows why: a call to `jim_sine_at` per sample (separate
translation unit, not inlined), and branchy saturation and envelope logic per
sample. A sine voice should cost roughly 10–15 cycles. This is M1's starting
line. Also measured: a portable `(int64_t)a * b` compiles to a `__muldi3`
library call on Blackfin, which led to ADR 0002's no-64-bit rule.

Caveat: the simulator models neither cache nor SDRAM latency; cycle counts are
lower bounds that hold for L1-resident code and data.

Correction (2026-11-28, during E7): not a lower bound. The simulator also
models no pipeline stalls and charges fixed costs for branches, so its counts
are an instruction-level estimate; see docs/architecture.md, "What simulator
cycle counts mean". Also, this run's 64-block warm-up ended inside the
2,735-frame attack, so the 79 mixed attack and sustain blocks; E7 measures
them separately (80.5 sustain, 74.7 attack on this same code).

## E7: Fast primitives for the sine voice (2026-11-28, M1.1)

**Question.** Can the sine voice get from 79 to ≤ 15 cycles/sample/voice
without changing one output bit?

**Benchmark change first.** `bench/bench_engine.c` now measures two phases
separately: *attack* (blocks 0–63, all 16 voices' envelopes ramping) and
*sustain* (blocks 128–327, all held at full level; the headline). E5's
64-block warm-up ended inside the 2,735-frame attack, so its 79 mixed both.
The per-voice figure is printed in tenths, rounded up. Re-measured on the
unchanged E5 code: **sustain 80.5, attack 74.7.**

**Steps and results** (`stress16`, 16 voices, 32-frame blocks; simulator
cycles per block, then per sample per voice):

| Step | Sustain | Attack |
|---|---|---|
| E5 code, new benchmark | 41,201 (80.5) | 38,196 (74.7) |
| Inline sine, branchless `fixed.h` with builtins, block kernel in C, engine split into sustain and ramp paths | 12,763 (25.0) | 17,100 (33.4) |
| Stop GCC carrying a counter just to compute the final phase | 12,219 (23.9) | — |
| Assembly kernel for `jim_sine_mix_block` (11 instructions/sample) | 7,865 (15.4) | 16,297 (31.9) |
| Kernel register diet (3 callee-saved registers instead of 5) | 7,833 (15.3) | — |
| Assembly kernel for `q31_mul_q15_block` (output stage, 6 instructions/sample) | 7,431 (14.6) | 15,927 (31.2) |
| Same counter fix in the ramp loop | **7,368 (14.4)** | **14,808 (29.0)** |

16 sustained voices now use 2.5% of the 44.1 kHz budget (was 14%).

**What made the difference.**
- *Inlining and block APIs* turned per-sample calls into hardware loops
  (`LSETUP`): the call to `jim_sine_at` per sample is gone.
- *Branchless saturation*: `q31_add_sat` is `R0 = R0 + R1 (S)`
  (`__builtin_bfin_add_fr1x32`), `q15_mul_q31` is `R0 = R0.L * R1.L`
  (`__builtin_bfin_mult_fr1x32`); the portable definitions use masks instead
  of branches. GCC does not if-convert the obvious ternary, so masks matter.
- *The envelope* no longer needs a per-sample state change: saturating at
  `Q31_MAX` and clamping at 0 reproduce its end points, so the step is
  cleared once after the block. Sustained voices take a constant-gain path.
- *GCC's ceiling.* Its best sine loop was 17 instructions: 32×32 multiplies
  (the fraction is unsigned 16-bit, so no `(IS)` 16×16 form), two 16-bit
  loads, redundant extensions. The assembly kernel uses one load from a
  packed table (`jim_sine_packed`: `a` in the high half, `b − a` in the
  low half; generated, 2 KB), the mixed-mode multiply `(M, IS)` for signed
  × unsigned, and a half-register add for the rounded interpolation.

Final inner loop of `jim_sine_mix_block_bfin` (one sample):

```
R5 = R3 >> 0x7 || R4 = [P1] || NOP;               fraction; packed table word
R3 = R3 + R2 (NS) || [P0++] = R0 || NOP;          next phase; store previous sample
R5 = R4.L * R5.L (M, IS) || R0 = [I0++] || NOP;   d * f; load accumulator
R5 = R5 + R6 (NS);                                + 0x8000
R5.L = R5.H + R4.H (NS);                          rounded interpolation + a: q15 sine
R4 = R3 >> 0x17;                                  next index
P1 = R4;
R5 = R5.L * R1.H;                                 q15_mul_q31(sine, gain)
R5 = ASHIFT R5 BY R1.L;                           >> headroom shift
P1 = P2 + (P1 << 0x2);                            next table address
R0 = R0 + R5 (NS);                                accumulate
```

**Bit-exactness.** The golden hash `0x37a03779` is unchanged, on the host and
in the simulator, with the block-size invariance test passing. Every fast
path is checked in the simulator against its portable definition (and the
scalar ones against 64-bit references): edge cases, every table segment at
fraction edges, random sweeps, lengths 0, 1, 2, odd, and in-place use.
Mutation check: six deliberate bugs planted in the two kernels (rounding
constants, operand signedness, a dropped final store) all made the tests
fail. A seventh, a wrong circular-buffer base in `q31_mul_q15_block`, cannot
change output (it only moves one unused look-ahead read) and the simulator
has no memory protection, so the in-bounds guarantee of that read is
established by review, not by test.

**Caveats.**
- Simulator cycles are an instruction-level estimate (docs/architecture.md):
  no stalls, cache or SDRAM. The kernel leaves some data-to-pointer slack
  for the table address, but hardware will still stall there; expect the
  device figure to be higher. M1.6 measures it.
- The mixed-mode multiply and circular addressing are proven against the
  simulator's model of them. The simulator agrees with the ISA definition
  of `(M)` (first operand signed), but the test vectors must also run on
  hardware (M1.6) before the kernels are trusted there.
- BF524 silicon anomalies have not been reviewed against the two hand-written
  kernels. Do that before they run on a device.
- The attack path (29.0) is still GCC's per-sample envelope loop. M1.3 moves
  envelopes to control rate, which replaces it.

## E8: Band-limited at 1x versus oversampled at 2x (2026-11-28)

**Question.** The plan's thesis 1 says band-limited oscillators at 44.1 kHz
can replace rendering every voice at 88.2 kHz, as the stock firmware does
(op1-sdk: voices render 128 samples per 64-frame block, then a decimator
removes 22–44 kHz). Is that true for aliasing?

**Method.** `jimos-osc-probe <note> <prefix>` (`platform/host/osc_probe.c`)
writes a bare sawtooth four ways: naive and polyBLEP (`jim/dsp/osc_blep.h`)
at 44.1 kHz, and both at 88.2 kHz through a 127-tap Kaiser half-band
decimator (host floating point, about −100 dB stopband: a best case for
oversampling). `tools/audio_stats.py --tone` measures non-harmonic energy
relative to the fundamental (8192-point Blackman-Harris FFT, ±3 bins around
each harmonic counted as harmonic).

| Note | naive 1x | **naive 2x (stock-like)** | **polyBLEP 1x (ours)** | polyBLEP 2x |
|---|---|---|---|---|
| C5 523 Hz, < 5 / 10 / 20 kHz | −23.5 / −20.4 / −16.9 | −29.6 / −26.6 / −23.4 | **−64.9 / −53.7 / −35.5** | −66.6 / −65.5 / −56.2 |
| C6 1047 Hz | −20.6 / −17.4 / −14.0 | −26.4 / −23.5 / −20.4 | **−61.7 / −50.1 / −32.9** | −62.8 / −61.8 / −53.4 |
| C7 2093 Hz | −17.3 / −14.5 / −10.8 | −23.4 / −20.6 / −17.4 | **−61.9 / −48.8 / −29.1** | −67.7 / −64.3 / −50.3 |

(dB re fundamental, cumulative below each frequency.)

**Result.**
- Oversampling a naive oscillator buys about 6 dB: the aliases of its
  harmonics above 44.1 kHz still fold into the audible band.
- polyBLEP at 1x is 35–40 dB cleaner than naive at 2x below 5 kHz, 30 dB
  below 10 kHz. Thesis 1 holds against naive oversampling.
- But 2-point polyBLEP misses the M1.4 target (≤ −60 dB up to C6) above
  about 5 kHz: its residual aliasing sits near Nyquist. polyBLEP at 2x would
  meet it everywhere, at roughly twice the oscillator cost.
- We do not know that the stock oscillators are naive (many stock engines
  are FM, sampled or wavetable). This compares approaches, not products.

**Follow-up: 4-point polyBLEP** (integrated cubic B-spline over 4 samples;
`blep4` in the probe, floating point, as a quality reference before writing
a fixed-point version):

| Note | 2-point (ours) | **4-point, 1x** | 2-point at 2x |
|---|---|---|---|
| C5, < 5 / 10 / 20 kHz | −64.9 / −53.7 / −35.5 | **−66.7 / −66.3 / −47.5** | −66.6 / −65.5 / −56.2 |
| C6 | −61.7 / −50.1 / −32.9 | **−62.8 / −62.5 / −45.1** | −62.8 / −61.8 / −53.4 |
| C7 | −61.9 / −48.8 / −29.1 | **−68.2 / −66.7 / −41.0** | −67.7 / −64.3 / −50.3 |

The 4-point form matches 2x oversampling below 10 kHz while staying at 1x;
above 10 kHz 2x is still 8–9 dB better. Its correction runs on 4 samples
per step instead of 2, so in fixed point it should cost a few cycles per
voice rather than doubling the oscillator pass. Not yet measured: its
high-frequency droop (a cubic B-spline also smooths the top harmonics a
little) and the fixed-point cost. Recommendation: implement it in fixed point
next and measure both; keep 2x as the fallback.

## E9: A real subtractive voice: cost, stereo, voice count (2026-11-28)

**The voice** (`engines/sub`): a polyBLEP saw, a polyBLEP pulse (difference
of two saws) detuned up to 30 cents with its width swept by a per-voice
triangle LFO, a trapezoidal state-variable low-pass (`jim/dsp/svf.h`) with
cutoff from a parameter, an ADSR and keyboard tracking, an amp ADSR,
velocity, and a constant-power stereo position per voice slot. Envelopes,
LFO, filter coefficients and gains run at control rate (32 frames, on an
absolute grid so output is block-size invariant; gains interpolated per
sample). 16 voices. Golden hash `0x327f3ea7`, identical on host and
simulator; block sizes 7, 32 and 64 identical.

**New primitives**, each with an exact definition, a portable version, a
Blackfin fast path proven equal in the simulator, and sweeps against 64-bit
references: `q31_sub_sat` (builtin), `q31_mul_q31` (three 16x16 partial
products, 0–3 LSB below the exact product; fast path inline asm with
`(M, IS)` mixed multiplies and saturating adds), `jim_blep_saw`,
`jim_svf_design`/`jim_svf_lowpass`, `jim_adsr_*`. Filter tests: DC gain,
resonant peak within 0.5% of the design frequency from 110 Hz to 7 kHz,
recovery from saturation at maximum resonance.

**Optimisation steps** (`stress16`, 16 voices, sustain, cycles/sample/voice):

| Step | Stereo | Mono |
|---|---|---|
| Plain C, portable primitives | 324.0 | 293.0 |
| `q31_mul_q31` as three 16x16 multiplies (inline asm) | 240.6 | 212.8 |
| polyBLEP correction behind a predicted-not-taken branch (bit-identical) | 199.0 | 172.0 |
| Voice split into three passes (oscillators, filter, gain): fewer spills | 192.8 | 170.1 |
| `q31_mul_q31` sum as two saturating adds: no constant, compare or doubling | **151.7** | **136.0** |

**Results.**
- **151.7 cycles/sample/voice in stereo** (target ≤ 250). 16 voices: 26.7%
  of the CPU mean; worst block 35% (16 simultaneous note-ons, about 1.5K
  cycles each for the divisions in voice setup).
- **Stereo costs 15.7 cycles/voice (10%)**: a second gain ramp, multiply
  and accumulate per voice.
- **Fixed cost about 330 cycles per block, 4,831 per voice per block**
  (fit of 4 and 16 voices). In the simulator, **29 voices fit in 50% of the
  CPU, 38 in 65%**. Hardware will be slower by a factor M1.6 measures.
- High notes (C6 to D#7) cost 157.6 (+4%): band limiting works near edges.
- Footprint: engine code 5.2 KB, state 1.9 KB for 16 voices, DSP tables
  4.1 KB; all within the M1.2 L1 budgets (16 KB each).
- No clipping with all 16 voices at full velocity (peak −4.2 dBFS).
- Where the cycles are now: oscillators about 60 instructions per sample,
  filter 52, stereo gains 26. The filter as a hand-scheduled kernel using
  the MAC accumulators is the next obvious step if it matters.

**Comparison with the stock firmware and op1-sdk (with care).**
- op1-sdk's simulator figures for its engines on the same ISA: MONO 3 (3
  oscillators, 4-pole ladder) 23–37K cycles per voice per block of 128
  samples at 88.2 kHz, that is 360–580 cycles per output frame per voice;
  LOFI 6.5–11.6K (100–180). Our 2-oscillator voice: 152. Not the same
  instrument; the 2x rate alone accounts for half the difference.
- Stock engines on the device (op1-sdk, measured): 15–20% of the CPU for a
  6-voice engine, about 2.5–3.3% per voice; dsynth about 8% per voice. Ours:
  1.7% per voice, but in the simulator. Until M1.6 gives the
  hardware-to-simulator ratio, this is suggestive, not a result.

## E10: What drawing the screen costs (2026-11-28)

**Question.** How much CPU does a UI renderer need, and does the display
threaten the audio budget?

**Method.** `bench/bench_gfx.c` (prototype, not a module): RGB565 kernels
drawing into a 32x32 tile (2 KB, fits L1), in the simulator.

| Kernel | Cycles/pixel |
|---|---|
| Solid fill (two pixels per 32-bit store) | 0.55 |
| Coverage-mask blend (anti-aliased glyphs, icons, shapes; `0x07E0F81F` spread trick) | 17.3 |
| Anti-aliased line (Wu), per pixel touched | 35.5 |
| Tile copy to frame buffer by the CPU | 1.08 |

**Frame model:** 320x160, every pixel redrawn: fill all, blend 40% of the
area, a 320-point anti-aliased waveform, copy out: **459K cycles per frame,
3.4% of the CPU at 30 fps, 6.8% at 60 fps.** Most frames change far less.

**What this says.**
- Drawing arithmetic is cheap. The blend kernel is naive C (17 cycles; 5–8
  is realistic with zero-coverage skipping and two pixels per word).
- The real risks are memory and timing, which the simulator does not model:
  a frame buffer is 100–200 KB (it cannot live in L1), and Opus measured
  ordinary RAM reads costing about 2x while the display sends a frame.
  Rendering into L1 tiles and moving them by DMA keeps the CPU out of
  SDRAM; audio code and state stay in L1, untouched by that contention.
- Unknowns that decide the design: the panel's interface and controller
  (can it take partial-window writes, so only changed tiles are sent?), and
  how the stock firmware moves the frame (DMA or CPU). Both can be observed
  in op1emu. See [system-budget.md](../plans/system-budget.md).

## E6 (planned): Does TE-BOOT accept a plaintext application?

Build a minimal JimOS image (no encrypted blocks, SDRAM only, then copy hot code
to L1), place it in an op1emu NAND image as `OP1_vdk.ldr`, boot through the real
TE-BOOT and observe: runs, rejected, or decrypted into garbage. Needs NAND
provisioning (op1emu `tools/provision_nand.py` and `mkyaffs2`). Decides the
hardware path for M2.
