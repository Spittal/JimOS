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
| E6 | Will TE-BOOT run a plaintext image we built? | In op1emu, yes, but not through TE-BOOT: the boot ROM loads the application from NAND block 4, steered by TE's INIT routine (OTP key, COM); our plaintext image boots and runs bit-exact. Hardware unconfirmed |
| E7 | Can the sine voice reach ≤ 15 cycles/sample, bit-exact? (M1.1) | Yes: 14.4 sustain, 29.0 attack; golden hash unchanged |
| E8 | Band-limit at 44.1 kHz, or oversample like the stock firmware? | polyBLEP at 1x beats naive at 2x by ~40 dB below 5 kHz; 4-point polyBLEP matches 2x below 10 kHz |
| E9 | What does a real subtractive voice cost, in stereo, and how many fit? | 151.7 cycles/sample/voice stereo, 136.0 mono; 29 voices in 50% (simulator) |
| E10 | What does drawing the screen cost? | Full 320x160 redraw ≈ 459K cycles: 3.4% CPU at 30 fps (simulator, L1 tiles) |
| E11 | Hardware versus simulator cycles (M1.6) | Warm: compiled engine code within 1% of the simulator (16 sub voices 77,674 vs 77,625); hand-written sine kernel 1.18x; cold cache inside TE +7-9K cycles a block |
| E12 | Why does the sine kernel run 18% over on the device? | A load-to-use stall the simulator doesn't charge: using the loaded table word one instruction after its load runs 18% over, three instructions after it 9.4%, at any placement (E12c). Not the cache: warm, table in cache or L1 costs the same; cold, the 2 KB table costs about 2,900 cycles to refill. The library kernel now uses the faster schedule |
| E13 | 4-point polyBLEP in fixed point | matches the float reference; aliasing -62.5 to -66.7 dB below 10 kHz (2-point: -48.8 to -53.7); +6.5% voice cost (+18.6% on high notes); top harmonics 1.4-6 dB duller than 2-point |
| E14 | Can a JimOS image boot on the emulated OP-1? | Yes: draws on the panel, and the sub engine renders there bit-exact (hash `0x327f3ea7`) |
| E15 | How does TE-BOOT's upload install an application? | It unpacks the whole package into YAFFS2, then writes `OP1_vdk.ldr` raw from block 4, unchanged and unchecked beyond the package CRC-32; `te-boot.ldr` only if its version string is not 2.30 or the file name has `FRC`. In op1emu TE-BOOT's own installer put our plaintext image at block 4 and the ROM booted it bit-exact. The OTP writes are only on a `.KEY` file's path |
| E16 | Can JimOS drive the panel exactly as TE-BOOT does? (M2.1) | In op1emu, for the 400x200 panel, yes: 65 register writes (not 51), read-backs, pauses up to 100 ms and power/reset over I²C, replayed step for step (96,360 steps). TE-BOOT has three other panel paths; the driver stops where they part. The test unit's panel is most likely variant A (8-bit, 320x156) |
| E17 | Can JimOS drive panel variant A as TE-BOOT does, and which probe answers does TE-BOOT accept? (M2.1) | In op1emu, yes: variant A's 28 steps and its per-frame command, step for step; the image shows on an emulated A panel. TE-BOOT tests only the low bytes of reads 2 and 3 for A (`FE 94`) and B (`57 61`), and `EF` for C2; our B test was stricter, now the same. B and C2 still stop the driver, with no frame sent |
| E18 | Does the hello package pass the emulator gate, the last check before hardware? (S2, S5) | Yes: TE-BOOT's own installer installs `JIMOS.OP1` (12,888 bytes), blocks 0-3 unchanged, the image at block 4 byte for byte; the boot ROM boots it for all four panels and every panel check passes. Planted NAND changes, bad packages and a callback-flagged image are refused |
| E19 | The first hardware run: why was the screen black? | The driver read the panel's probe answers after releasing the read strobe; a real panel has let go of the bus by then, so "is it A?" read "no" and the default script ran on an A panel (harmless: its I²C steps are A's, its bus words were ignored). Also missing: the PPI's timers and PH9 low. Fixed, the driver now fails closed, and op1emu now catches all three |
| E20 | What does the real panel answer to the probes? (the panel diagnostic image) | Run: white for about 2 s at power-on, then black; no text. So the frame did not reach the screen (E21). Built: the driver may go on in an owner-confirmed variant's script, TE-BOOT's expander set-up joins the scripts, and `PANELDG.OP1` shows the probes' words on screen; gated on A, A with unreadable answers, and B |
| E21 | Does a frame written by the CPU over the bus show where the PPI's did not? (diagnostic v2) | Run: white for about 3 s at power-on, then black; neither frame appeared (E22). `PANELDG.OP1` v2 writes its screen over the bus first ("GPIO FRAME"), then through the PPI ("PPI FRAME"), and shows PLL_CTL and PLL_DIV |
| E22 | Does setting the clocks as TE-BOOT does change the outcome? (diagnostic v3) | Run: white for a few seconds, then black; no text. The clock was not it (or not all of it). INIT leaves the PLL as the boot ROM set it; TE-BOOT sets 400 MHz core and 80 MHz system clock before the panel; the image now does the same, first thing |
| E23 | How does the stock firmware drive this unit's panel? (read-only register snapshot, on the device) | Not as TE-BOOT's panel-A path does: 16-bit RGB video, continuous: line and frame syncs from timers 0 and 1, the PPI clock from timer 7 (80 MHz / 21), a one-descriptor DMA loop over 334 lines of 240 pixels (512-byte stride), two frame buffers. PLL 400/80, cycle counter on, no watchdog |
| E24 | Why did every replay of TE-BOOT's panel path fail on the test unit? (static reading of TE-BOOT and the stock firmware) | TE-BOOT has a fifth panel path, Samsung (SPI-configured, RGB-streamed), chosen when an I²C read of the embedded codec's register 0 succeeds with a nonzero value; op1emu's codec answers 0, so no trace ever took it. The test unit takes it, as the stock firmware's identical SPI/RGB set-up (E23) shows. Every hardware run replayed the wrong panel's path |
| E25 | Does TE-BOOT take the Samsung path in op1emu when the codec answers as a real one? | Yes. With the codec answering 0x97 and an SPI controller modelled, TE-BOOT sends its 84 SPI bytes and streams RGB video exactly as the stock firmware does on the unit (E23), and its menu shows, with a "shift + 4. Flip Display" line the other panels' menus lack |
| E26 | Can JimOS follow TE-BOOT's Samsung path exactly? | In op1emu, yes: the hello image and the panel diagnostic play 156 steps (I²C writes, PH9, 28 SPI packets) and 27 timer, PPI and DMA values, all the same as TE-BOOT's, and show on the emulated Samsung panel. The codec read chooses the path, as TE-BOOT's does. The test unit's menu cannot tell A from Samsung (a factory-tested unit gets a shorter menu); the panel is Samsung by E23 |
| E27 | Does JimOS run on the unit at all? | Yes: with a 20 s (8-billion-cycle) wait first, the screen stayed black 54 s, then went white for about 5 s, then black. The white is JimOS's panel power-up; the boot clock is about 150 MHz. The black comes about 5 s after a script that ends in 0.32 s |
| E28 | Which step lights the panel, and which darkens it? | Expander 0x20 output latch B = 0x28 (bit 5) lights it white; about 6 s later it goes dark by itself, whatever the script is doing. The SPI set-up and display-on change nothing visible. Port H's multiplexer and the frame-done status, now as TE-BOOT's, changed nothing |
| E29 | What does the unit's codec answer? | Nonzero: the panel lit at 10 s. By TE-BOOT's own test the unit is the Samsung board, and the Samsung script is the right one. Register by register (op1emu) the image leaves the panel's pins, SPI, timers, PPI and DMA as TE-BOOT does; on the unit the panel still never takes the set-up |
| E30 | A diagnostic channel over USB | **The panel shows JimOS's frame** (first time; shifted sideways, wrapping), and the unit enumerates on a Mac with the report: codec 0x9700, Samsung script 169 steps, SPI received only 0xFF, PLL found 0x2000/0x0005 |
| E31 | Which part of the video frame does the panel show? | Columns x of about 21 to 340 (wrapping past 333) and rows y of about -31 to 118 (the top rows from the line before, samples 209-239), to about 2 pixels |
| E32 | The panel's window to the pixel | 320 x 160 panel rows: columns x 21-340 (wrapping, mod 334); rows: 30 rows of the line's held last sample (y 239), then samples 0-129. With TE-BOOT's timing only 320 x 130 of the frame shows |
| E33 | All 160 rows (`PPI_DELAY` 0), and which pin is the power switch | All 160 rows show samples 0-159. PG0 is not the switch: it is the key expander's (0x22) interrupt. With USB in, TE-BOOT (menu and upload mode) turns off when the switch goes off and the unit reboots; JimOS keeps running |
| E34 | A restart over USB, into TE-BOOT with COM held | Works: `tools/op1_usb.py --reboot` with COM held opens TE-BOOT's menu with USB in (second try; the first, a brief boot screen, then JimOS again) |
| E35 | JimOS drawn in the panel's window; the restart in the main image | With screen column 0 at frame line 311: left (yellow) and top (cyan) edges show; the right (magenta) one is driven but sits under the bezel; the bottom row (159) does not show. JimOS's screen: 320 x 160, the right column and bottom row not to be relied on |
| E36 | One core behind a hardware layer: a headless simulator and the Blackfin | Yes: `jimos-sim` runs the shell from scripts against golden screens in milliseconds; the same core, as `jimos-os`, boots through TE-BOOT in op1emu and draws the same screen |
| E37 | The log over USB | In op1emu, `./jimos log --target emu` reads jimos-os's log (text or JSON) over USB/IP; the ring's edge cases pass on both targets. Not yet on the unit |
| E38 | Which pin is each key? | All 57 keys and 4 encoders measured on the unit, every one where op1emu's map puts it (docs/hardware/keys.md). The volume knob is not on the expanders |
| E39 | The keys drive the shell; the safe area | On the unit the keys and encoders drive the shell, and the safe area works (bottom 15 rows, by eye); but the picture shifts at redraws (E40) |
| E40 | The picture shifts at each redraw | The PPI underruns (PPI_STATUS UNDR, read on the unit): the core's SDRAM copy starves the video DMA. A frame-order copy helped, not enough; the copy now goes by memory DMA, which yields to the video. `SHELL3.OP1` still underran on the unit |
| E41 | Drawing in L1 tiles | Fixed on the unit: no underrun in about 247 redraws. The core draws 32 x 32 tiles in L1, memory DMA moves them, and the core makes no SDRAM traffic to draw. Tiles equal the whole scene pixel for pixel (both targets) |
| E42 | The safe-area finder | Measured on the unit: visible columns 0–316, rows 0–146 (the bezel hides 3 columns and 13 rows). Safe area 0,0,317,147 |
| E43 | The codec's clock, outputs off | On the unit, no clock reaches SPORT0 in either direction (0 words; the transmit FIFO full). Next: read the stock firmware's SPORT, DMA and pin set-up with `jimos.regs` 0.3.0 |
| E44 | The stock audio set-up, read statically | Codec clock 16.9344 MHz (R8 0x22), 32-bit I²S, the SPORT bits (stereo at bit 9); before audio the stock raises expander 0x27's only output (GP5), which TE-BOOT holds low. `CLOCK3.OP1` does the same; pending the unit |
| E45 | Run an image from RAM over USB | Works on the unit: `./jimos run` starts an image in 0.2 s, the screen and log carry over, and a hanging image is restarted into the installed base by the watchdog |
| E46 | Is the stock firmware's other codec (0x4A) on this board? | No: it doesn't answer, and the bit that would power it is an input on this board. The built-in codec is the one |
| E47 | The screen blanker | After 30 s without input: black but for a moving dim dot; the first input wakes it. Simulator and op1emu |
| E48 | The core plays an instrument | Keyboard notes and synth-mode encoders drive the sub engine; the simulator renders it, and in op1emu the notes come out of SPORT0 (captured by a new WAV patch). On the unit, waiting for the codec's clock |
| E49 | The core clock; do codec writes take? | CCLK 400.03 MHz against USB frames (CLKIN 25 MHz; CLKBUF already on). Codec writes take (R0 read back) |
| E50 | SPORT as clock master, codec as slave | Silent. The codec has no master clock; the power manager (a rail only the stock switches on) is the remaining suspect |
| E51 | The stock power-manager writes, read statically | In progress: the stock firmware writes PM register 1 = 0x02 at start-up (TE-BOOT never does); register 2 holds four 2-bit regulator fields. Meanings need the LTC3576 data sheet |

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

**The voice** (`modules/sub`): a polyBLEP saw, a polyBLEP pulse (difference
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

## E11: Hardware versus simulator cycles (M1.6, 2026-11-28)

**Question.** How far are the simulator's cycle counts from the OP-1's, for
exactly the code they count?

**Method.** Option A of the plan: an Opus 2 plugin (`local/opus-measure/`,
not in the repository: it builds against the Opus kit's headers). The
measured code is `bench/device_measure.c` and everything it calls (sine and
sub engines, runner, scenarios, DSP). `local/opus-measure/gen_sources.py`
compiles it with the bfin-sim build's exact flags to assembly, and checks
that the assembly gives the same code bytes and relocations as the build's
objects; the kit only assembles it. Checked after linking: all 20 measured
functions are instruction-identical to `bench_device_mirror.elf`.

On the device, inside the audio interrupt (`opus_on_block_end`), each audio
block renders one 32-frame block twice through two runners with identical
state: *first* (caches as the OS left them) and *second* (warm, the same
work). State and buffers are in L1 data memory (`opus_fast`); code runs from
SDRAM through the instruction cache (the kit cannot put plugin code in L1).
The outputs must match each other and the simulator's hashes. The simulator
half is `bench_device_mirror` (same core, same cases).

**Things that would have made it inaccurate, and what was done.**

| Risk | Handling |
|---|---|
| The kit compiles with GCC 13.3 `-O2`; ours is GCC 14.2 `-O3` | ship our compiler's assembly; verified identical code |
| Fetch alignment (64-bit) differed between images: most functions sat 4 bytes off the simulator's | `-falign-functions=8` in the bfin toolchain file, `.balign 8` in the two kernels; now every measured function has the same address mod 8 in both. Sound and simulator cycles unchanged. The plugin shows the loader's placement mod 32 to confirm |
| Engine state in SDRAM: about 2x read cost while the display sends a frame | state, runners and buffers in L1 (`opus_fast`), as JimOS plans |
| Interrupts landing inside a timed block | best of 4 runs per phase, plus the smallest single block |
| Different work on the device | output hash per case must equal the simulator's; first and second renders compared every block |
| Caches off | the plugin reads IMEM_CONTROL and DMEM_CONTROL (reads only) and shows them |
| Plugin switched off for CPU use | developer mode; heaviest case about 27% of a block (simulator), lightest first |

**What it cannot show.** Code in L1 instruction SRAM (JimOS's plan): *second*
is the nearest stand-in (warm cache hits cost what L1 does). It also can't
show whether display DMA slows L1-resident audio, and it doesn't test without
TE's own load.

**Simulator reference** (cycles per 32-frame block; first, second within 5):

| Case | Attack mean | Sustain mean | Sustain min | Worst | Hash |
|---|---|---|---|---|---|
| sine stress16 | 14,813 | 7,373 | 7,373 | 18,993 | `0xb1123cc9` |
| sub held1 | 5,367 | 5,348 | 5,336 | 6,729 | `0xf22ddcfa` |
| sub held4 | 19,736 | 19,657 | 19,589 | 25,201 | `0x5e2a4126` |
| sub held8 | 38,966 | 38,799 | 38,593 | 50,311 | `0xb1da0aeb` |
| sub stress16 | 77,992 | 77,630 | 77,173 | 102,111 | `0xd6e146a1` |

**Result** (device, 2026-11-28, Opus 2, developer mode, idle on the synth
screen; panel photos). Setup: instruction cache on (`IMEM_CONTROL` 0x7),
data bank A as cache (`DMEM_CONTROL` 0x101b), state in L1, code at an
address 0 mod 32, timer overhead 1 cycle. **All five hashes equal the
simulator's; first and second renders never differed.**

Cycles per 32-frame block, device:

| Case | 1st attack / sustain | 2nd attack / sustain | Sustain min 1st / 2nd | Worst 1st / 2nd |
|---|---|---|---|---|
| sine stress16 | 17,687 / 11,172 | 16,345 / 8,676 | 8,882 / 8,674 | 33,254 / 20,328 |
| sub held1 | 12,738 / 12,556 | 5,433 / 5,410 | 9,079 / 5,363 | 22,129 / 6,955 |
| sub held4 | 27,602 / 27,482 | 19,770 / 19,702 | 23,425 / 19,583 | 42,962 / 25,419 |
| sub held8 | 47,489 / 47,312 | 38,978 / 38,815 | 42,854 / 38,542 | 74,708 / 50,619 |
| sub stress16 | 86,685 / 86,422 | 78,019 / 77,674 | 81,906 / 77,130 | 122,915 / 101,732 |

Device divided by simulator (second, warm):

| Case | Sustain mean | Sustain min | Attack mean | Worst |
|---|---|---|---|---|
| sine stress16 | 1.178 | 1.178 | 1.104 | 1.070 |
| sub held1 | 1.013 | 1.006 | 1.013 | 1.034 |
| sub held4 | 1.003 | 1.000 | 1.002 | 1.009 |
| sub held8 | 1.001 | 0.999 | 1.000 | 1.006 |
| sub stress16 | 1.001 | 0.999 | 1.000 | 0.996 |

**Findings.**

1. **For GCC-compiled engine code, the simulator is right to within about
   1%** when code and data are in fast memory (warm cache, L1 data). The
   sub engine with 16 voices: 77,674 cycles a block on the device against
   77,625 simulated. Some blocks run slightly *under* the estimate (the
   simulator's fixed branch costs are pessimistic), which matches op1-sdk's
   unexplained "faster on the device".
2. **The hand-written sine kernel runs 18% over** (16.9 instead of 14.4
   cycles/sample/voice). Likely cause, not yet proven: its loop moves the
   table index from a data register into P1 and uses P1 as an address two
   instructions later, a pipeline stall the simulator does not charge.
   GCC's scheduler knows these hazards, so its code didn't show any. Rule
   until a fix proves it: every assembly kernel needs a device measurement,
   not just a simulator count.
3. **Code from SDRAM after TE's own work costs a fixed 7-9K cycles a block**
   (first minus second: 7,146 / 7,780 / 8,497 / 8,748 for 1, 4, 8, 16
   voices; 2,496 for the smaller sine engine). That is refilling the
   instruction cache with about 5 KB of engine code, not a per-voice cost:
   3% of a block, 25% of a single voice's block. JimOS's plan to keep audio
   code in L1 instruction memory removes it; under the stock OS it is the
   price of a plugin.
4. **M1 in hardware terms.** 16 sub voices: 26.8% of the CPU warm (L1-like),
   29.8% cold inside TE; worst block (16 note-ons at once) 35.0% warm, 42.3%
   cold. The hardware target (≤ 65%) is met with room to spare. Per voice,
   1.67% (warm) of the CPU at 44.1 kHz, measured on the device.

**Not measured:** display DMA contention against L1-resident audio code (no
L1 code in a plugin), and the case without TE's load. Next: reschedule the
sine kernel and measure again on the device, to test the stall explanation.

## E12: The sine kernel's 18% on the device (2026-11-28, run 2026-11-29)

**Question.** E11 measured the hand-written sine mix kernel 18% over its
simulator count, while compiled code matched within 1%. Is it the pipeline
hazard in its loop (the table index moved from a data register into P1, then
used by P1's address arithmetic two instructions later and by the load after
that), or something else (multiply results used straight away)?

**Method.** Three schedules of the same 11-instruction loop, bit-identical
output (simulator: same hash), timed alone on 256 frames on the device by
the measurement plugin (page 6, "kernels"):

| Kernel | Move into P1 → P1 arithmetic | P1 arithmetic → load | First multiply → its use | Simulator, 256 frames |
|---|---|---|---|---|
| `k0` (E7 schedule) | 2 instructions between | 1 | 0 | 2,883 |
| `k1` | 4 | 2 | 0 | 2,886 |
| `mix` (now the library's) | 3 | 2 | 2 | 2,888 |
| `mul` (block multiply, for comparison) | none in the loop | | 0 | 1,588 |

The library kernel now uses the `mix` schedule. It needs a fourth saved
register (2 instructions a call: sine engine sustain 7,370 → 7,402 cycles a
block in the simulator); the golden hash is unchanged.

**Result** (device, 2026-11-29, plugin 0.2.0, same setup as E11: `i 7 d
101b`, state in L1, timer overhead 1; this time the code sat at 8 mod 32,
not 0). All five engine hashes equal the simulator's, first and second never
differed, and the four sine kernels agree.

Engine cases, cycles per 32-frame block, device (simulator second sustain in
brackets):

| Case | 1st attack / sustain | 2nd attack / sustain | Sustain min 1st / 2nd | Worst 1st / 2nd | 2nd sustain ÷ sim |
|---|---|---|---|---|---|
| sine stress16 | 19,409 / 12,087 | 16,340 / 8,710 | 9,413 / 8,708 | 33,293 / 20,360 | 1.177 (7,400) |
| sub held1 | 11,433 / 11,252 | 5,405 / 5,387 | 8,072 / 5,368 | 27,143 / 6,722 | 1.008 (5,343) |
| sub held4 | 25,881 / 25,736 | 19,746 / 19,675 | 22,392 / 19,592 | 40,688 / 24,968 | 1.001 (19,652) |
| sub held8 | 44,972 / 44,887 | 38,954 / 38,800 | 41,102 / 38,547 | 74,392 / 50,061 | 1.000 (38,794) |
| sub stress16 | 84,246 / 83,710 | 78,005 / 77,659 | 79,479 / 77,132 | 125,438 / 101,154 | 1.000 (77,625) |

Kernels alone, 256 frames, best of 8 (one call per audio block):

| Kernel | Device | Simulator | Ratio |
|---|---|---|---|
| `k0` | 4,706 | 2,883 | 1.63 |
| `k1` | 4,999 | 2,886 | 1.73 |
| `mix` | 4,302 | 2,888 | 1.49 |
| `mul` | 1,793 | 1,588 | 1.13 |

**Findings.**

1. **The new schedule did not help where it counts.** Inside the engine
   (warm, the second render) the sine voice runs 8,710 cycles a block
   against E11's 8,676 with the old kernel: the same 1.177 ratio, plus the
   32 cycles of the extra saved register. Moving the index into P1 one
   instruction earlier, and the multiply's use two later, changed nothing.
   So the hazard explanation, at least at these distances, is wrong or
   incomplete. About 2.5 cycles a sample per voice are still unexplained.
   The sub engine and the placement change (8 instead of 0 mod 32) left the
   compiled code's match at 1.000-1.008.
2. **The standalone kernel numbers don't measure the pipeline.** Each was
   one call per audio block, so TE's code ran before every call: code and
   the sine table (2 KB, cached from SDRAM) start cold each time, and "best
   of 8" never sees a warm call. `mul`, which reads no table, is 13% over;
   the sine kernels are 49-73% over, about 1,400-2,100 cycles: consistent
   with refilling the table's 64 cache lines from SDRAM (20-35 cycles each),
   not proven. Their order (`mix` <
   `k0` < `k1`) doesn't follow the hazard distances either, so it's not
   evidence for or against them.

**E12b (prepared, plugin 0.3.1).** Results now come back as a text file
as well as on the panel: when a measurement finishes, the plugin's main
thread writes every figure to `/yaffs2/mod/jimos/measure.txt` (an Opus
folder, `mods/jimos/measure.txt` on the USB disk in disk mode), only if
`opus_flash_headroom` allows, rewriting the same small file each time. It
is the first time our code writes on the device: Opus's file API, the
plugin's own folder, nothing else; no photos to transcribe.

**What 0.3.0 added.** Each kernel step now calls the kernel
twice on the same input in one audio block, cold then warm, like the engine
cases, and keeps the best of each over 8 steps. A fifth kernel, `mix l1`
(`bench_sine_mix_kt`), is the library's loop reading a copy of the table in
L1 data memory (in the measurement struct, which the plugin places in
`opus_fast`). The kernel page also shows each kernel's address mod 32.
Simulator (the same for cold and warm): `k0` 2,888, `k1` 2,877, `mix` 2,886,
`mix l1` 2,892, `mul` 1,601; the sine hash `0x6c341377`. The plugin's code is
instruction-identical to `bench_device_mirror.elf` (24 functions; libgcc's
`__modsi3` differs and is not measured).

What the answers mean:
- warm `mix` near 1.18 × 2,886 and `mix l1` near 1.0: reading the table
  through the data cache costs the extra cycles, even when it hits. Fix:
  the table goes in L1 (JimOS's plan already puts DSP data there).
- warm `mix` and `mix l1` both near 1.18: the loop itself stalls; compare
  `k0`, `k1` and `mix` warm for which schedule matters.
- warm everything near 1.0: the 18% is something about the engine around
  the kernel (its call pattern or buffers), not the loop.

**E12b result** (device, 2026-11-29, plugin 0.3.1, read from
`mods/jimos/measure.txt`; same setup: `i 7 d 101b`, state in L1, code at
8 mod 32). All hashes equal the simulator's again; every warm call matched
its cold one. Kernels, 256 frames, best of 8:

| Kernel | Cold | Warm | Simulator | Warm ÷ sim | Cold − warm | Loop start mod 32 |
|---|---|---|---|---|---|---|
| `k0` | 9,045 | 3,416 | 2,888 | 1.183 | 5,629 | 6 |
| `k1` | 6,475 | 3,150 | 2,877 | **1.095** | 3,325 | 0 |
| `mix` | 6,328 | 3,414 | 2,886 | 1.183 | 2,914 | 24 |
| `mix l1` | 3,483 | 3,420 | 2,892 | 1.183 | 63 | 18 |
| `mul` | 1,668 | 1,609 | 1,601 | 1.005 | 59 | |

(Loop start: the function's address mod 32 on the device plus the loop's
offset in the function, from the simulator build's disassembly; the code
is identical.) The engine cases repeat 0.2.0's: sine 2nd sustain 8,760
(1.184), sub 1.000-1.015.

**Findings.**

1. **Warm, a cache hit costs what L1 does.** `mix` and `mix l1` are the
   same loop reading the same table from the data cache and from L1 SRAM:
   3,414 against 3,420. The 18% is not the cache.
2. **Cold, the table is nearly all of the cost.** `mix l1` cold is only 63
   cycles over warm (the code refilling the instruction cache); `mix` cold
   is 2,914 over: refilling the 2 KB table from SDRAM, about 45 cycles per
   32-byte line. For JimOS: DSP tables in L1 data memory, not cached SDRAM,
   or every block that follows other work pays this. (Under TE's OS, E11's
   7-9K "first" penalty is mostly this too.)
3. **The loop itself stalls about 2 cycles a sample,** and the schedule
   matters: `k0` and `mix` 1.183 (2.06 cycles a sample over), `k1` 1.095
   (1.07 over). What `k1` has and `k0`/`mix` lack: the loaded table word
   (`R4 = [P1]`) is used by the first multiply three instructions later, not
   one. That fits a load-to-use stall that the simulator does not charge.
   E12's hypotheses (the P1 move, the multiply result) don't fit: `mix`
   fixed both and gained nothing.
4. **Not yet ruled out: placement.** `k1`'s loop starts at 0 mod 32 (two
   instruction cache lines), `mix`'s at 24 (three). The loop start mod 8
   does not matter (`mix` 0, `mix l1` 2: the same warm time). E12c
   separates the two.
5. **The block multiply is right** (1.005): its loads are used two
   instructions later.

**E12c (prepared, plugin 0.4.0).** Four kernels, two schedules at two
placements: `k1` and `mix` (the library's), each with its loop starting
0 and 24 bytes past a 32-byte boundary (NOP padding before `LSETUP`, run
once; each loop start exported as a symbol, and the plugin reports where
it really landed). Simulator, warm: `k1 a0` 2,914, `k1 a24` 2,897,
`mix a0` 2,910, `mix a24` 2,910 (the padding costs about 20-30 cycles a
call); `mul` 1,601. The plugin's 32 functions are instruction-identical
to `bench_device_mirror.elf`.

- `k1` faster than `mix` at both placements: the load-to-use distance.
- Each schedule faster at one placement than the other, `k1` ≈ `mix` at
  the same one: placement in instruction cache lines.

**E12c result** (device, 2026-11-29, plugin 0.4.0, `mods/jimos/measure.txt`;
the loops landed where intended: 0 and 24 mod 32). All hashes equal the
simulator's; no cold/warm mismatch.

| Kernel | Cold | Warm | Simulator | Warm ÷ sim |
|---|---|---|---|---|
| `k1 a0` | 8,847 | 3,187 | 2,914 | 1.094 |
| `k1 a24` | 6,292 | 3,170 | 2,897 | 1.094 |
| `mix a0` | 6,453 | 3,440 | 2,910 | 1.182 |
| `mix a24` | 9,213 | 3,438 | 2,910 | 1.181 |
| `mul` | 1,678 | 1,607 | 1,601 | 1.004 |

**Placement doesn't matter; the schedule does.** Each schedule costs the
same at both placements (within 17 cycles in 3,000), and `k1` beats `mix`
by the same 0.09 at both. So the 18% is a load-to-use stall: with one
instruction between the table load and the first use of the loaded word
(`k0`, `mix`) the loop runs about 2.1 cycles a sample over; with three
between (`k1`), about 1.1 (a smaller stall or a different one, not yet
located). Cold times vary by 3,000 cycles between runs of the same code
(what TE's OS did just before): only warm times compare schedules.

**Decision.** The library kernel (`core/dsp/src/bfin/sine_mix.S`) now runs
`k1`'s loop: same output (golden hashes unchanged), simulator sine engine
sustain 7,402 cycles a block (unchanged), expected about 8% faster on the
device. **Rule for assembly kernels:** use a loaded register no sooner than
three instructions after its load, and measure warm on the device (E12b's
cold/warm method) before trusting a simulator count.

**Confirmed in the engine** (device, plugin 0.4.1, the new library kernel;
`local/emu-runs/device/e12d-measure-041.txt`). The sine engine's second
sustain fell from 8,742 to **8,247 cycles a block** (−5.7%; 1.114 × the
simulator's 7,402, from 1.18), where 8,100 was expected: the engine has
more around the kernel. All five hashes unchanged; the sub cases within 0.2%
of 0.4.0. The warm kernel times repeated 0.4.0's to the cycle (3,187,
3,170, 3,440, 3,438, 1,607): warm device numbers are exactly reproducible.
Sine voice on the device: 16.1 cycles a sample per voice (was 17.1).

## E13: 4-point polyBLEP in fixed point (2026-11-28)

**Question.** E8's float reference showed the 4-point form matching 2x
oversampling below 10 kHz. What does it cost in fixed point, and how much
does it dull the top harmonics?

**Method.** `jim_blep4_saw` (`jim/dsp/osc_blep.h`): x = distance / increment
in Q15 from the 2-point form's reciprocal, the integrated cubic B-spline
`h(x)` in Q30 from 16x16 products (`1/2 - 2x/3 + x^3/3 - x^4/8` below one
sample, `(2-x)^4/24` from one to two), correction `±2h` in Q31. Fundamentals
under 11,025 Hz (four samples a cycle); the engine falls back to 2-point
above. Tests: exact naive output two or more samples from the step, a 64-bit
reference at 40,000 random pitches and phases within 2^19, largest jump 1.2
full scale (2-point 1.5). The probe (`jimos-osc-probe`, now with
`blep4fx`) and `audio_stats.py --tone`, which now also prints each
harmonic's level against an ideal saw's 1/k.

**Aliasing** (non-harmonic energy, dB re fundamental, < 5 / 10 / 20 kHz):

| Note | 2-point | **4-point fixed** | 4-point float | 2-point at 2x |
|---|---|---|---|---|
| C5 | −64.9 / −53.7 / −35.5 | **−66.7 / −66.3 / −47.5** | same | −66.6 / −65.5 / −56.2 |
| C6 | −61.7 / −50.1 / −32.9 | **−62.8 / −62.5 / −45.1** | same | −62.8 / −61.8 / −53.4 |
| C7 | −61.9 / −48.8 / −29.1 | **−68.2 / −66.7 / −41.0** | same | −67.7 / −64.3 / −50.3 |

**Brightness** (harmonic level against an ideal saw, dB, C5; C6 and C7
within 0.5 dB up to 15 kHz):

| | ~5 kHz | ~10 kHz | ~15 kHz | ~20 kHz |
|---|---|---|---|---|
| 2-point | −0.4 | −1.5 | −3.5 | −6.3 |
| **4-point** | **−0.8** | **−2.9** | **−7.0** | **−12.5** |
| 2-point at 2x | −0.1 | −0.4 | −0.9 | −1.5 |

**Cost** (`sub (blep4)`, the same engine built with `JIM_SUB_BLEP4`;
simulator, which E11 showed within 1% of the device for compiled code):

| Scenario | 2-point | 4-point | Change |
|---|---|---|---|
| stress16 (16 voices, mid range) | 151.7 | 161.6 | +9.9 (+6.5%) |
| high16 (C6 to D#7) | 157.6 | 186.9 | +29.3 (+18.6%) |

Golden hash of the variant `0xbfc08a9e`, identical on host and simulator,
block-size invariant.

**Findings.**
- The fixed-point form is indistinguishable from the float reference (to
  0.1 dB in every figure). It meets −60 dB to 10 kHz at every note tested;
  2-point misses it above about 5 kHz.
- It costs 6.5% of a voice in the middle of the range and 18.6% on high
  notes, where cycles are short and four of every few samples need the
  correction. 16 voices stay under 33% of the CPU.
- The price is brightness: the B-spline acts like a gentle fixed low-pass,
  1.4 dB duller than 2-point at 10 kHz and 6 dB at 20 kHz. It is the same at
  every pitch, so a fixed high-shelf after the mix could restore much of it
  (not built). With the voice's low-pass filter closed below about 8 kHz it
  makes no audible difference.
- Not decided here: which form the sub engine uses. That is a sound choice
  (cleaner highs against a slightly darker open filter); both are built,
  `jimos-render chords out.wav sub-blep4` renders the 4-point one.

## E6: Does TE-BOOT accept a plaintext application? (2026-11-28)

**Question.** Will the stock boot chain load and run an application image we
built (plaintext, no TE-encrypted blocks, no TE trailer)? Decides the hardware
path for M2.

**Answer (emulator).** The question was put the wrong way round: on a unit
with its OTP key, TE-BOOT does not load the application at all. The boot ROM
does, from a raw NAND boot area, steered by a small INIT routine at the start
of `te-boot.ldr`. Through that path op1emu boots our plaintext image and it
runs bit-exact (hash `327F3EA7`). The stock image does not run in op1emu,
because its callback blocks need the real key, which the emulator does not
have.

**First attempt (host-loaded TE-BOOT).** `scripts/emu-e6.sh [image.ldr]`: an
op1emu NAND whose YAFFS2 root holds the image as `/yaffs2/OP1_vdk.ldr`
(TE-BOOT's path, from its strings), built with op1emu's provisioning
functions and `mkyaffs2` (yaffs2utils `1edc168`, built in `.cache/yaffs2utils`
with the macOS `dirname()` fix from op1emu's docs/nand-provisioning.md),
TE-BOOT given to op1emu as its LDR argument. With our image and with the
stock one alike, TE-BOOT shows its menu without COM held and issues no NAND
command. The OTP fake key (`OP1EMU_OTP_FAKE_KEY=1`) changes nothing there.
Both are explained below.

**The NAND boot area (verified in op1emu, from ADI's BF526 boot ROM).**
Disassembly of the ROM op1emu runs (`ext/bfin_sim/bf526-0.2.h`), checked
against the NAND trace:
- The ROM resets the chip, issues `0x50` (op1emu: "unknown command",
  harmless), reads the ID and takes the geometry from ID byte 4
  (`0xEF0075B4`): 2048-byte pages, 64-byte OOB.
- It reads each page as eight 256-byte chunks (NFC page size 256,
  `0xEF007438`) and checks each against a 22-bit ECC stored in the OOB as a
  little-endian word at offset 8 × chunk (ECC0 in bits 0-10, ECC1 in bits
  11-21; `0xEF007AA2`, `0xEF007B28`). An uncorrectable chunk stops the boot
  in the ROM's error loop (`0xEF00074E`, called from `0xEF0079E8`): this is
  what the first probe (`local/emu-runs/boot-probe/`, OOB left erased) hit.
- A block is skipped as bad unless OOB byte 63 of its pages 0 and 1 is `0xFF`
  (`0xEF0078D8`).
- The LDR stream starts at page 0, byte 0 and runs through consecutive pages.

`tools/emu_nand_boot.py install <nand> <file.ldr> [block]` writes an LDR in
that format (ECC computed as op1emu's NFC model computes it; whether that
equals the silicon's NFC bit for bit is not checked). With the stock
`te-boot.ldr` at block 0, op1emu started with no LDR argument boots TE-BOOT
through the ROM: NAND trace reads pages 0-127, then its menu
(`local/emu-runs/bootrom-1/`). TE-BOOT still never touches NAND.

**TE's INIT routine decides (verified).** `te-boot.ldr`'s first DXE ends
with an INIT block the ROM runs after loading it. It reads OTP pages `0xD0`
(into the ROM's boot structure) and `0xD8` (key present if non-zero), and
the COM key through I/O expander `0x25` (pin 12 of the 16-bit port, active
low). Then:

| OTP key page 0xD8 | COM held | ROM continues with | Run |
|---|---|---|---|
| empty | no | TE-BOOT (rest of the stream): menu | `e6-20261128-212927` |
| set | no | **block 4**, with TE's block callback | `e6-20261128-214347` |
| empty | yes | **block 4**, with TE's block callback | `e6-block4-hello-nokey-com` |
| set | yes | TE-BOOT: menu (a shorter one) | `e6-block4-hello-key-com` |

Inference: a real OP-1 has its key and boots its application without COM,
so the application lives raw at block 4 (consistent with op1emu's maintainer
booting "behind a real device's boot area, blocks 0-131"), and TE-BOOT runs
only when COM is held. The callback the INIT routine installs decrypts, in
each block the LDR marks CALLBACK, 8 bytes of every 24 with XTEA (32 rounds)
under the OTP key; the stock application's 46 CALLBACK blocks and its
trailer (the same 8 bytes every 24) fit that. Our image has no CALLBACK
blocks, so the callback never touches it.

**Result.** `scripts/emu-e6.sh --boot-rom [image.ldr]`: `te-boot.ldr` at
block 0, the image at block 4 (YAFFS2 as before), synthetic OTP with the
made-up key (`OP1EMU_OTP_FAKE_KEY=1`, patch 0003), COM not held.
- (a) `jimos-emu-hello.ldr`: the ROM reads TE's DXE0 (pages 0-1), then block
  4; the panel shows `JIMOS`, the sub engine's golden hash `327F3EA7` and
  49,759 cycles per block (`local/emu-runs/e6-20261128-214347/`).
- (b) stock `OP1_vdk.ldr` (control): the ROM reads all of it (blocks 4-20),
  then nothing ever reaches the panel (no PPI or panel-bus activity in 60 s;
  `local/emu-runs/e6-20261128-214407/`). Expected: its callback blocks were
  decrypted with a made-up key. op1emu cannot show the stock image booting
  this way without a real unit's key.

**What this does not show.**
- That the hardware behaves the same: the ROM and its ECC check ran in an
  emulator, and our image was put at block 4 by this tool. On a device,
  something has to write it there: presumably TE-BOOT's upload mode
  ("Writing firmware..."), whose handling of a plaintext image, and whether
  it adds or checks anything, is not yet known.
- That the device has no other check: the callback only decrypts, and the
  parts of the INIT routine read so far verify nothing, but not all of it
  has been read.
- Our image does not set up PLL or SDRAM itself (op1emu does not model
  either); what TE's INIT routine sets up before block 4 is not yet read.

**Side finding (host-loaded TE-BOOT).** TE-BOOT v2.30's main loop stays in
its menu while a flag it copies from MCP23017 `0x20` pin GPA6 is set; op1emu
ties that pin high (`src/cpu/cpu.cpp`, "TODO: this bit controls
DAT_01f007e0"). Tied low (a local, unkept change), TE-BOOT instead shows
`R. 00244` and, with no OTP key, loops animating the LEDs. Neither path
reads NAND. What drives GPA6 on an OP-1 is unknown.

**Caveat that stays.** The emulator's OTP is synthetic. This project never
reads or writes a real unit's OTP (SAFETY.md S1), so the stock image's
decryption can only be checked on a device.

**Hazard noted for later.** TE-BOOT's strings show it programs OTP from a
`KEY` file found in upload mode ("Signature Key programming succeeded!").
Any future flashing guide must make sure no such file is ever present.

## E14: The first JimOS image, on the emulated OP-1 (2026-11-28)

**Question.** Can we build an image the OP-1's loader format accepts, and
does our code run in the OP-1's environment as it does in the simulator?

**Method.** `platform/op1/`: a linker script (code in L1 instruction SRAM at
`0xFFA00000`, data in L1 bank A, stack in the scratchpad, frame buffer in
SDRAM at `0x02000000`), startup code, and an emulator-only display driver
that streams frames through the PPI as TE-BOOT does (no controller register
writes: [display.md](../hardware/display.md)). `tools/mkldr.py` writes the
LDR (its `check` reads both stock images without a problem: every header
checksum cancels). `jimos-emu-hello` draws a test pattern, then renders the
sub engine's `chords` scenario through the runner and shows the output hash
and cycles per block. Booted directly: `op1emu <nand> jimos-emu-hello.ldr`.

**Result.** It boots, draws the right way up (screenshot checked pixel by
pixel at the border), and shows **`327F3EA7`**, the sub engine's golden hash:
the engine runs bit-exact inside the emulated OP-1 as on the host and in the
simulator. 49,759 cycles per 32-frame block (op1emu's issue model, one cycle
per instruction packet, so this is an instruction count like the simulator's,
not a hardware time). Image: 14,040 bytes; 8.3 KB of code.

**Limits.** Direct boot uses op1emu's host-side loader, which checks nothing:
this proves the image's layout and our code, not that TE-BOOT or the boot
ROM would accept it (E6). The image does not power or initialise the panel,
so it is for the emulator only and must never be flashed.

## E15: How TE-BOOT's upload installs an application (2026-11-28)

**Question.** What does the stock TE-BOOT v2.30's "1. Upload firmware" do
with an `.op1` package: what it reads, where each part goes, whether it
transforms or checks the application, when it rewrites TE-BOOT itself, and
what in that path writes OTP? Every hardware install would take this path
(SAFETY.md, "how the OP-1 boots").

**Method.** Static: TE-BOOT's code runs from SDRAM (`te-boot.ldr`'s second
DXE, `0x4`-`0x29294`), disassembled from the flat image with
`bfin-elf-objdump`. Addresses below are TE-BOOT SDRAM addresses; strings in
L1 data (`0xff80....`, `0xff90....`) were tied to code by their load
instructions. Dynamic: patch 0004 (`OP1EMU_UPLOAD_PACKAGE`) makes the
host-loaded stock TE-BOOT select upload mode, skip its USB disk setup
(which waits for a USB host op1emu cannot provide on macOS) and call its
own installer on a file, then its YAFFS2 unmount; TE-BOOT's directory scan,
and so its KEY-file path, never runs. The NAND starts as a unit's would:
stock TE-BOOT at block 0, stock application at block 4 (`emu_nand_boot.py`),
YAFFS2 from block 132. After the install the boot ROM boots that NAND with
the synthetic key and COM not held (E6's path to block 4). Test packages,
their builder and run script stay in `local/upload-analysis/`; runs in
`local/emu-runs/upload-*/`.

**The upload loop (`0x648`; verified, static).** After the USB disk is
ejected TE-BOOT scans its RAM disk's root (FatFs). Per entry: skipped if its
size is 0, its name starts with `.` or `_` (so macOS `._` files are
ignored), or it is 15 MiB (`0xF00000`) or larger (`0x732`-`0x750`).
Otherwise the whole file is read to `0x01000000`, then:
- name contains `.KEY` (`strstr`, `0x7f4`): the KEY path, below;
- name contains `.OP1` (`0x884`), and no package has been installed yet in
  this scan (`0x89a`): `RBT` in the name sets a reboot flag, `FRC` a force
  flag (`0x8a4`, `0x8c2`), "Found firmware package...", YAFFS2 mount
  (`0x1af2`), the installer `0xefca(0x01000000, size, force)`, unmount,
  "Done!" or "No firmware written. Try again.".
The names are FatFs `FILINFO.fname`, a 13-byte 8.3 name (inferred from its
offset, `FP-0x57`, 9 bytes after the size), so the matches are on the
upper-case short name. Only the first package that installs is used.

**The installer, `0xefca` (verified, static and in op1emu).**
1. CRC-32 of bytes 4.. against the little-endian word at 0; a mismatch
   prints "Wrong CRC-32, aborting!" and writes nothing (`0xeff0`-`0xf028`;
   run `upload-badcrc`: NAND unchanged).
2. Deletes `/yaffs2/te-boot.ldr` and `/yaffs2/OP1_vdk.ldr` (`0xf04e`,
   `0xf05e`).
3. LZMA-alone, then tar, streamed into YAFFS2: **every** member is written
   to `/yaffs2/<name>`, directories created (`0xede8`, `tar.cpp`). Each tar
   header's checksum is checked and its magic compared with `"ustar "` over
   6 bytes (`0xebc2`-`0xebd4`): GNU tar format is required. A POSIX
   (`ustar\0`) archive fails: "ERROR: Missing ustar tag! Decode failed,
   aborting!", boot area untouched (run `upload-posix`). Only types `0`/NUL
   (file) and `5` (directory) are handled.
4. If `/yaffs2/te-boot.ldr` now exists: "Updating te-boot..." and the
   TE-BOOT updater (below), then the file is deleted again (`0x1370`).
5. If `/yaffs2/OP1_vdk.ldr` exists: "Writing firmware..." and the
   application writer `0x1388`. The file stays in YAFFS2.
6. Neither: "No firmware found.", returns 0.

Member order in the tar does not matter: TE-BOOT acts on the two fixed
paths after unpacking everything.

**The application writer, `0x1388` (verified).** Erases blocks 4-131
(`0x8482`: 128 blocks; a block whose erase fails is marked bad), then reads the file 128 KiB at a time and programs one block per
read from block 4 on (`0x833c`). It parses nothing: no LDR header, FIRST
block argument, CALLBACK block, trailer, signature, version, size or OTP is
looked at. Each page is read back and compared; a failing block is marked
bad (OOB of pages 0 and 1 zeroed, `0x8132`, which the ROM's byte-63 check
then skips) and the data is retried, up to 3 times, on the next block
(`0x8378`; the remap through the bad-block list at `0xff907400` is read,
not run). Blocks already marked bad before the install are not looked up
(no OOB read in `0x8482`; inferred). ECC is the NFC's, written
in the boot ROM's format (`0x78f8`: per 256 bytes, ECC0 | ECC1 << 11 with
bits 22-31 set, at OOB offset 8 × chunk, the next 4 bytes `0xFF`).
In op1emu:
- `upload-jimos-only` (package: our `jimos-emu-hello.ldr` as `OP1_vdk.ldr`,
  nothing else) and `upload-jimos-teboot` (plus stock `te-boot.ldr`): block 4
  holds the image byte for byte, blocks 5-131 are erased, blocks 0-3 are
  unchanged; the boot ROM then boots it and the panel shows `JIMOS`,
  `327F3EA7`, 49,759 (`boot/boot.png`). **TE-BOOT's own installer accepts a
  plaintext image and the result boots** (emulator).
- `upload-stock` (the stock `op1_246.op1`): blocks 4-20 hold `OP1_vdk.ldr`
  byte for byte. TE's encrypted blocks are written as shipped; nothing is
  re-encrypted with the unit's key.
- The block's tail after the file's end is whatever was in TE-BOOT's
  128 KiB buffer, not `0xFF` (seen in op1emu). The ROM stops at the FINAL
  block, so this is harmless.
- TE-BOOT's ECC words have bits 22-23 set. `tools/emu_nand_boot.py` first
  wrote them as 0 (the ROM masks them, so both booted); it now leaves them
  set, and its `check` matches every page TE-BOOT wrote bit for bit (block 4
  of both installs, and all 128 pages of the TE-BOOT it rewrote with `FRC`).

There is no upper bound: an application larger than the 128 erased blocks
(16 MiB less bad blocks) would be programmed into block 132 on, YAFFS2,
without an erase (inferred from the loop at `0x13ec`, which stops only at
the end of the file).

**When TE-BOOT rewrites itself (`0x1068`, verified, static; one run).**
Only if the package contains `te-boot.ldr`. It reads up to 256 KiB, then:
- 0x3FF00 bytes or more: "te-boot too large, abort...", skipped;
- contains `te_boot_version:2.30` and the force flag is clear: skipped
  ("te_boot skipped", seen in `upload-jimos-teboot` and `upload-stock`);
- otherwise it parses the number after `te_boot_version:` (a float) and
  copies the running TE-BOOT's per-unit data into the new image in RAM: the
  factory test results after "Test results goes here:" (version ≥ 1.1) and
  the 54-byte CMEL gamma calibration after "CMEL gamma values:" (≥ 2.05;
  below that it is skipped, with "No room for gamma calibration in target
  te-boot" if calibration is present and not forced). Below 2.3: "version
  number ... is too low", skipped. So only a version ≥ 2.3 is ever written.
- If still accepted: erases blocks 0-3 (`0x84e4`) and writes the image
  from block 0, 128 KiB per block, through the same block writer.

So with the stock 2.30 file TE-BOOT is rewritten only when the package's
file name contains `FRC` (run `upload-force-teboot`: "te_boot written",
blocks 0-1 rewritten). In op1emu the result equals `te-boot.ldr` byte for
byte, because the emulated TE-BOOT carries the stock placeholders. On a
unit, TE-BOOT's stored image carries that unit's test results and gamma
calibration (they are read from TE-BOOT's own L1 data, loaded from NAND
blocks 0-1), so a unit's blocks 0-1 are probably not byte-identical to
`te-boot.ldr` (inferred).

**What writes OTP (verified, static; not exercised).** The boot ROM's
`bfrom_OtpWrite` (`0xEF00001C`) is called in exactly two functions, and
those are called only from the `.KEY` branch of the upload loop:
- `0x8b04` (from `0x81e`), as soon as a `.KEY` file has been read and
  before its content is looked at: unless OTP page `0xDF` already reads
  `TEENAGE ENGINEER` (`0x88a0`), it powers OTP programming (`0x3bec`) and
  writes that string to page `0xDF`.
- `0x8bfc` (from `0x5d2`, inside `0x1da`): the KEY file is plain text with
  `0x10=` and `0xd0=` lines, or hex that is first XTEA-decrypted (`0x3f2`)
  with a key built from TE-BOOT's table `0xff8040c0` and OTP page 4. Each
  line names a page and 128 bits; a page that differs is programmed.
No function pointer to either was found in TE-BOOT's data. The installer
(`0xefca` and everything it calls) does not touch OTP. **Trigger: any file
whose 8.3 name contains `.KEY` on the upload disk** (e.g. `X.KEY`),
non-empty, under 15 MiB, not starting with `.` or `_`. The package's
contents cannot trigger it: tar members go to YAFFS2, and nothing reads a
KEY file from there.

**What a JimOS package has to be (emulator evidence).** CRC-32 (LE) over
the rest, LZMA-alone (`5d 00 00 80 00`, size unknown, as TE's), a GNU tar
holding `OP1_vdk.ldr` = our plaintext LDR. Nothing else is needed:
without `te-boot.ldr` the TE-BOOT updater does not run at all. With the
stock one, as SAFETY.md S2 currently requires, it is skipped only because
its version string is `2.30` and the file name lacks `FRC`; dropping it
from packages would remove that dependence, but that is a change to S2,
not made here. The file name: a plain 8.3 name
ending `.OP1`, without `FRC`, `RBT` or `.KEY`, e.g. `JIMOS.OP1`. Under
15 MiB, and the image well under 16 MiB.

**Limits.** All dynamic results are op1emu's: its NAND and NFC models, a
synthetic OTP, and a hook that skips the USB disk and the directory scan
(those two parts are static analysis only). The `.KEY` path was read, not
run. The ECC format is TE-BOOT's as the code computes it; whether op1emu's
NFC model equals the silicon is still open (E6). The stock application
contains the same `tar.cpp`, `flasher.cpp` (with `te_boot_version`) and
boot-block NAND writer; when it uses them is not known.

## E16: The panel bring-up, at the pin level (2026-11-29, M2.1)

**Question.** What exactly does TE-BOOT put on the panel's bus and on I²C to
bring the panel up, and can a JimOS image do the same, step for step?

**Method.** Patch 0005 (`OP1EMU_PIN_TRACE`) logs every core access to GPIO
ports F and G, the pin function registers and the TWI controller, with the
guest cycle. Stock TE-BOOT v2.30 booted to its menu with it and the I²C trace,
deterministic: `local/emu-runs/pins-teboot/`. `tools/panel_script.py` decodes
the bit-banged bus (data on PORTF; RS PG2, RD PG4, CS PG5, WR PG11; a word
latched when WR rises) and generates the script; the same tool compares an
image's traces with TE-BOOT's. `scripts/emu-panel-check.sh` does both runs.

**What TE-BOOT does** (docs/hardware/display.md has the detail):

- 65 register writes, each followed by a `0x0F00 | register` word and a read;
  E14's reading from op1emu's own panel log had 51, because it took a word as
  latched at WR's falling edge, where TE-BOOT sometimes sets the data later.
- Pauses: 40 ms around the power manager's writes, 10/20/60/60/20/10 ms
  between the stages of register 0x20's power-up, 100 ms after `0x03 = 0x04`,
  40 ms before the last step.
- I²C interleaved: the power manager's register 2 (0x00, then 0x03) and
  expander 0x20's port B (0x00, 0x08, 0x28; a 0x20 pulse): the panel's supply
  and reset, inferred. On the real boot path INIT does none of these, so the
  application must.
- A 218-word read-back pass before, a 96,000-word memory clear (400 x 240) in
  the middle, the window set again for 200 lines and four more writes after,
  then the pins handed to the PPI.
- PG14 is set high by INIT before the application runs (a power hold,
  inferred); TE-BOOT's later pin writes preserve it.
- I²C per write: clear status, flush the FIFO, address, first byte, master
  transmit of two bytes, second byte on XMTSERV, wait for MCOMP; three clock
  settings (about 75, 100 and 400 kHz).

**Result.** `panel_sequence.def` is now the whole script (388 steps, SAFETY.md
S8 revised); `platform/op1/panel.c` plays it, with timing never shorter
than TE-BOOT's, and `platform/op1/twi.c` (S4) sends its I²C steps, refusing
anything not allowlisted, always at the slowest clock. The hello image runs
it first. Booted the real way (boot ROM, INIT, block 4), its traffic equals
TE-BOOT's: 96,360 steps in the same order, none sooner after the step
before, and no pin register value TE-BOOT never wrote. The display and the
golden audio hash (`0x327f3ea7`) are unchanged.

**Panel variants.** TE-BOOT does branch on the reads. With patch 0006
answering the probes as Hundekraft documented them, TE-BOOT takes three other
paths: B (SSD1963) and C2 at 376x188, and A, an 8-bit DCS-style controller,
at 320x156 (display.md, "Panel variants"). op1emu cannot show A's 8-bit
frames; the traces are complete. The driver now checks the same answers and
stops where the paths part: booted as A, B and C2 it sends 8, 5 and 13 steps,
each exactly the start of TE-BOOT's own traffic for that panel
(`emu-panel-check.sh`, `panel_script.py prefix`).

**The test unit's panel.** The user's photo of TE-BOOT's menu on their OP-1
fits about 330 x 170 panel pixels, with the text about 18 pixels in: most
likely variant A, not the 400x200 panel the script was recorded from. On it,
the hello image would stop after the second probe. A script for A is next.

**Not shown here.** What a real panel answers (op1emu echoes, or answers with
patch 0006's values); whether these four are all the variants. None of this
has run on hardware.

## E17: Panel variant A, and TE-BOOT's probe tests (2026-11-29, M2.1)

**Question.** E16 suggests the test unit has variant A (8-bit, 320x156), for
which the driver had no script. Can a JimOS image bring up A exactly as
TE-BOOT does? And which probe answers does TE-BOOT take as each variant?
If our test differed, a panel could get another variant's script.

**Method.** TE-BOOT v2.30 traced as in E16 with `OP1EMU_PANEL=a`
(`local/emu-runs/pins-teboot-a`), and with the display trace
(`local/emu-runs/display-teboot-a`). Two op1emu patches:

- 0007: with 8-bit packed PPI data, a line is half as many pixels as
  `PPI_COUNT` + 1, so A's frames display;
- 0008: `OP1EMU_PANEL_ANSWER` replaces a variant's probe answer with chosen
  16-bit words.

A sweep (`local/panel-analysis/probe_sweep.sh`) booted TE-BOOT for 2.5 s per
answer and classified the run by which reference path its traffic followed
longest.

**Probe tests.** 37 answers (20 for A, 10 for B, 7 for C2):

- A: reads 2 and 3 after `0x04` must be `FE`, `94` exactly. Reads 1, 4 and 5
  are ignored; single-bit changes to `FE` or `94` (`FC`, `7E`, `FF`, `14`,
  `96`, `84`, `90`, `B4`, `95`) and changes to both are rejected.
- B: reads 2 and 3 after `0xA1` must be `57`, `61`; reads 1, 4 and 5 are
  ignored (`00 57 61 00 00` is B).
- C2: the read after `0x0F15` must be `EF` (`EE`, `6F`, `FF` and `00` are
  rejected).
- All three: the upper byte of each 16-bit read is ignored.

The driver's A and C2 tests already matched. Its B test required all five
bytes, so a B panel answering differently in reads 1, 4 or 5 would have been
B to TE-BOOT but the default to the driver. It is now TE-BOOT's test.

**Variant A's path.** It is the same as the default's for 20 steps: the
probes, then the panel's supply and reset pulse over I²C. It parts after the
reset, not at the probe. Then:

- standard display commands: sleep out (`0x11`), 21 ms, status reads (`0x04`,
  `0x09`-`0x0E`, 4 reads each);
- gamma (`0x26`), pixel format (`0x3A`: `05 95`), a 193-word colour table
  (`0x2D`), orientation (`0x36`: `C0 00`);
- a 153,600-byte memory clear (`0x2C`, 320 x 240 x 2), window (`0x2A`),
  tearing effect on (`0x35`), display on (`0x29`);
- the same PPI hand-over as the default panel;
- before each frame, `0x2C` sent over GPIO, with register select left high for
  the pixels.

PPI: `PPI_CONTROL` 0x008F (8-bit, packed), 312 bytes a line, 320 lines, about
30 frames a second.

**Changes.**

- `panel_sequence.def` holds one script per variant: DEFAULT (P1, unchanged)
  and A (P2, 187 steps). New steps:
  - a command and its parameters in one chip select (`CMD_PARAMS`, `PARAM`,
    `PARAM_RUN`, `END`), in TE-BOOT's pin order for them;
  - `FRAME_CMD`.
- The driver starts with DEFAULT. At the probe that names A it continues in
  A's script, because the two are identical up to that probe, which the
  checker verifies and the driver checks again.
- `check_safety.py` checks the structure: parameters only inside a command,
  nothing after the hand-over but one per-frame command, each variant's
  script the default's up to the probe that names it. 39 self-test cases.
- The display sends one frame per call, at the variant's size.
- The hello image sends no frame if the panel script stopped. Before, it
  streamed anyway, which on hardware would have put pixel words on the bus
  of a panel that was never set up.

**Result.** `emu-panel-check.sh`:

- default: 96,360 steps, the same as TE-BOOT's;
- A: 28 steps, the same as TE-BOOT's, plus the per-frame command;
- B and C2: 5 and 13 steps, the start of TE-BOOT's, and no frame.

The compare now judges pin registers by the bits each write changes (from the
trace's reads). TE-BOOT's read-modify-writes of PG3's input settings carry a
PG0 bit its menu code had set; the image's do not, and should not. The
image on emulated A shows "JIMOS", the A marker, the golden hash
`0x327f3ea7` and the colour bars at 320x156.

**Which panel is the test unit's?** TE-BOOT's menu as TE-BOOT renders it in
op1emu, per variant (display.md):

| Variant | Id line, share of the width | Text starts at |
|---|---|---|
| A | 62% | 3 px |
| default | 50% | 83 px |
| B | 52% | 120 px |
| C2 | 52% | 59 px |

The photo's id line spans about 60%. The owner then compared the unit's menu
by eye with the four emulated menus: it matches A's.

**Not shown here.**

- What a real panel answers to the status reads.
- Which byte of an A pixel leaves first. TE-BOOT's menu is only white on
  black, so it can't tell; the hello image's colour bars will.
- Anything on hardware.

## E18: The emulator gate, and the first package (2026-11-29, S2, S5)

**Question.** Does the package meant for the first hardware run pass every
check the emulator can make? And do the packaging tool and the gate refuse
what they should?

**Method.**

- `tools/mkpkg.py` builds the package as E15 found TE-BOOT reads it: a CRC-32,
  LZMA-alone (TE's properties), and a GNU tar whose one member is
  `OP1_vdk.ldr`.
- `scripts/emu-gate.sh` lays out a NAND as a unit's: stock TE-BOOT at block 0,
  the stock application at block 4, YAFFS2 at block 132.
- TE-BOOT's own installer installs the package (patch 0004).
- `tools/emu_gate.py nand` compares before and after.
- The boot ROM then boots the result with COM not held, once per panel
  variant, and `emu-panel-lib.sh` checks each against TE-BOOT's traces.
- Only if all pass does it write `build/gate/<package sha256>.json`, which
  `mkpkg.py release` requires.

**Result.** `JIMOS.OP1`, 12,888 bytes; image 25,944 bytes, SHA-256
`b7cd6e3d…`; package SHA-256 `931f9224…`. In 28 s:

- the installer returned success;
- blocks 0-3 were unchanged, spare bytes included;
- the image sat at block 4 byte for byte, and blocks 5-131 were erased;
- default panel: 96,360 steps, the same as TE-BOOT's, and a frame;
- variant A: 28 steps, the same as TE-BOOT's, two frame commands, and a frame
  showing "JIMOS", "A", the golden hash and the bars;
- B and C2: TE-BOOT's prefix, then no frame.

The record notes the TE-BOOT hash, the op1emu commit, a hash of its patches
and the JimOS commit. `mkpkg.py release` then copied the package to
`build/release/`.

**What is refused.**

- Package names with FRC, RBT or KEY, lower case, a leading `_`, or longer
  than 8.3.
- Output outside `build/`.
- A `te-boot.ldr` member, alone or with `OP1_vdk.ldr`.
- A POSIX tar, a wrong CRC-32, or an image that is not an LDR.
- An image with a callback-flagged block, which INIT would decrypt with the
  unit's key.
- A NAND with one changed byte in block 1, or one changed spare byte in
  block 1.
- `release` without a gate record.

**Limits.** Everything is the emulator's: its NAND and NFC, a synthetic key,
and an upload hook that skips the USB disk. Not shown here:

- the power switch (op1emu does not model it). The owner checked it instead
  (S7 item 4): it turns the unit off from TE-BOOT's menu on battery. TE-BOOT
  reads no port F or G pin and no I²C there (port H and interrupts were not
  traced), so the switch most likely cuts power in hardware
  (docs/first-flash.md);
- the real chip's ECC;
- variant A's byte order.

## E19: The first hardware run, and why the screen stayed black (2026-11-29)

**What happened.** The gated hello package (E18) was installed on the test
unit through TE-BOOT's upload mode. After that, every power-on without COM
showed a white screen, then black, and nothing else. TE-BOOT with COM still
worked, and its menu displayed normally.

**Cause 1: reads sampled too late.** TE-BOOT samples each panel read
about 500 cycles after pulling RD low, then raises RD (its trace). The driver
raised RD first, then sampled. A real panel stops driving the data lines when
RD rises; op1emu kept the last value on them, so the emulator never showed
the difference.

On the unit, the probe for variant A read nothing useful, "not A" was taken
as "the default panel", and the driver played the default panel's script on
the A panel. That was the failure S8's variant rule was written against. In
this case it was harmless:

- the default script's ten I²C writes are exactly the ten TE-BOOT makes for
  A, in the same order;
- its only command words are `0xA1` and `0x04` (reads every panel gets) and
  `0x00` (no-op);
- all its other words are parameters with no command taking them;
- the two frames went out with register select low, so the panel took each
  pixel's low byte as a command (`0x00`, `0xFF`, `0xE0`, `0x1F`) with no
  parameters;
- the panel never got sleep out or display on, so it stayed black. It works
  in TE-BOOT afterwards.

**Cause 2: no PPI clock or syncs.** A trace of every register write (op1emu
patch 0010), TE-BOOT against the image, both booted by the boot ROM on panel
A, showed TE-BOOT configuring timers 0, 1 and 7 before its first frame, and
restarting 0 and 1 each frame. Timer 7 is the PPI's clock (system clock / 7
for A, / 14 for the default panel); timers 0 and 1 are its line and frame
syncs (display.md). The image set none, so even a correct init would have
shown nothing.

**Cause 3, possibly: PH9.** TE-BOOT drives PH9 low about 2,300 cycles before
the panel's first I²C write, on every path (pin trace with port H, patch
0011). The image never touched port H, so after INIT PH9 was an undriven
input.

**Also seen.** TE-BOOT sets the PLL (`PLL_CTL` 0x2000, `PLL_DIV` 5:
400 MHz core, 80 MHz system clock) and caches; INIT does not, and neither does
the image. It runs at the chip's default clocks. Every wait the drivers make
is a cycle count, so it only gets longer. Left as is.

**Fixes.**

- Reads are sampled while RD is low.
- The driver fails closed: past the probe where the paths part, only a
  positively identified variant goes on. The default panel has no positive
  test yet, so it stops.
- PH9 low is the first step of both scripts (`JIM_PANEL_PORTH_LOW`, only PH9
  allowed; port H joins S8's protected registers).
- The display sets up and runs timers 0, 1 and 7 with TE-BOOT's values and
  order.

**Emulator.**

- op1emu's panel releases the bus when RD rises (patch 0009). The old driver
  then fails `emu-panel-check.sh` exactly as on the unit: on A it plays all
  96,360 default steps.
- `panel_script.py display` compares the image's timer, PPI and DMA values
  with TE-BOOT's.
- Result: A, 29 steps the same as TE-BOOT's, frame commands, and 24 display
  values the same; the default panel, B and C2 stop at the probe (9, 6 and 9
  steps) with no frame.

**Not known until the next run.**

- Whether these were all the gaps.
- PH9's role.
- Variant A's byte order.
- The white flash at power-on: whether the stock firmware shows it too.

## E20: The panel diagnostic image (2026-11-29, pending the hardware run)

**Question.** The second hardware run (E19's fixes) gave a black screen with
no white flash. On the first run the flash came with the panel's power-on,
which the fail-closed driver only reaches after the probe recognises A. So
most likely the probe still did not recognise the panel. What does it
actually read?

**Other sources.** None documents the panel below TE's firmware:

- op1r, Opus, Hundekraft's workshop and OP1PLAY draw through TE's code;
- Hundekraft's emulator infers the panel from the firmware, as we do (its PPI
  clock note: "inferred from the firmware, not from the board's wiring");
- op1hacks lists the parts: an MCP23017 expander, a "5810D" OLED supply, and
  a 320x240 panel with about 320x150 visible.

TE-BOOT is the only complete description, and it works on the unit.

**Also found.** TE-BOOT makes 54 I²C writes after its start-up and before
the panel: the expanders at 0x20 and 0x22-0x27 (pull-ups, interrupt set-up,
directions; 0x27's GPA5 becomes an output). INIT makes only the start-up
part on the real boot path. All 54 were already allowlisted (E3). The scripts
now include every I²C write TE-BOOT makes after its start-up
(`panel_script.py STARTUP_TWI`), and the driver leaves at least 100,000
cycles after each I²C write, so none comes sooner than TE-BOOT's.

**The image.** `jimos-diag-panel` calls `jim_op1_panel_init(&r, 'A')`: where
the decision probe identifies nothing, the driver goes on in A's script
(S8's owner-confirmed rule) and records it. It shows:

- the ten probe words;
- "ID OK" or "ID BY OWNER";
- the steps played;
- the colour bars.

The gate (`--confirmed A`) checks three panels:

- A with TE-BOOT's answers: 84 steps and 24 display values, the same as
  TE-BOOT's;
- A with answers that read as 0 (`OP1EMU_PANEL_ANSWER`): the same 84 steps,
  "ID BY OWNER";
- B: it stops at B's probe.

**What the run will tell.**

- A screen: the words show what the probe really reads, the probe can be
  fixed, and the bars show the byte order.
- Still black: the cause is after the probe (the display path) or in the
  power-up, not the probe.

**E20 result (2026-11-29).** Power-on: white for about 2 s, then black, no
text. White is the panel's supply coming on before it is set up; it came
with the default script on the first run too, so it shows power, not a
working set-up. That the earlier fail-closed run had no white means its probe
misread. The frame never appeared, so the probe words are still unknown.

The 2 s is a clue to the clock. TE-BOOT holds the panel in that state for
about 0.1 s, and the driver's pauses are cycle counts calibrated at 400 MHz.
TE-BOOT sets the PLL itself (400 MHz core); INIT does not. So the image
probably runs much slower (all pauses only get longer).

The register state at the first frame, TE-BOOT against the image in op1emu:
pin functions, directions and the multiplexer are the same (PG0's input bit
aside). Only the PLL, caches, interrupt set-up and the TWI's own registers
differ. So the frame path is configured as TE-BOOT's; what fails on hardware
is something op1emu does not model.

## E21: A frame written by the CPU (2026-11-29, pending the hardware run)

**Question.** Does the panel take pixels when the CPU writes them over the
bus, the way the script's memory clear is written, with no PPI and no
timers? That separates "the panel is not set up" from "the PPI path does not
work".

**The image.** `PANELDG.OP1` v2, after the confirmed-A script:

1. Draws its screen and writes it over the bus with
   `jim_op1_panel_frame_gpio`: command `0x2C`, then each pixel's high byte
   and low byte with RS high. It is titled "GPIO FRAME A", and the CPU sends
   each pixel's high byte first, the display command set's order.
2. Pauses 800 million cycles: 2 s at 400 MHz, longer at a slower clock.
3. Draws "PPI FRAME A" and streams it through the PPI.

Both screens show the probe words, ID OK or ID BY OWNER, the steps played,
`PLL_CTL` and `PLL_DIV` as found (TE-BOOT sets 0x2000 and 0x0005), and the
colour bars.

The compare accepts a CPU-written frame after the hand-over (the frame
command, then data words only, S8). Gated `--confirmed A`: A, A with
unreadable answers, and B all pass. The trace shows the frame command with
99,840 data bytes, then the PPI frame.

**Reading the result.**

| Seen | Meaning |
|---|---|
| "GPIO FRAME", then "PPI FRAME" | both paths work |
| "GPIO FRAME" stays | set-up works; the PPI path fails |
| black | set-up (or power) fails; the probe and PLL text never appears |

**E21 result (2026-11-29).** Power-on: white for about 3 s, then black.
Neither the CPU-written frame nor the PPI frame appeared.

## E22: The clocks (2026-11-29, pending the hardware run)

**Why.** TE-BOOT holds the panel powered and not yet set up for about 0.1 s
(the script's 101 ms pause, then the reset pulse); on the unit our image
shows white for 2-3 s. The driver's pauses are cycle counts, so the core
probably runs 15-30 times slower than 400 MHz.

TE-BOOT sets the PLL before anything else: wake-up only from the PLL
(`SIC_IWR0` = 1, `SIC_IWR1` = 0), `PLL_DIV` = 0x0005, `PLL_CTL` = 0x2000,
IDLE until it relocks, wake-up masks restored. That gives a 400 MHz core and
an 80 MHz system clock. INIT does not do this on the real boot path (the
register trace of INIT plus the image), so every JimOS run so far brought
the panel up at the boot ROM's clocks, with the bus timing, I²C clock and
PPI clock all scaled down from TE-BOOT's.

**Change.** `jim_op1_clocks_as_te_boot()` (`src/clocks.c`) runs that sequence
first in both images, and records `PLL_CTL`/`PLL_DIV` as found and
`PLL_STAT` after. In op1emu its writes are TE-BOOT's, in TE-BOOT's order. The
diagnostic (v3) shows `PLL <ctl> <div> <stat>`. Gated `--confirmed A`.

**E22 result (2026-11-29).** Power-on: white for a few seconds, then black,
no text. The owner counted the durations in their head, so E20-E22's timings
are rough and no conclusion rests on them.

## E23: The stock firmware's display set-up, read on the device (2026-11-29)

**Why.** Four hardware runs gave no feedback beyond white, then black. Every
difference found so far came from TE-BOOT in op1emu, not from hardware. On
the unit, Opus 2 runs plugins inside the stock firmware #246 while TE's own
driver keeps the screen working, so a plugin can read the working state.

**Method.** `jimos.regs`, an Opus 2 plugin kept in
`local/opus-regs/` (it builds against the Opus kit; not in this
repository). It is a deep plugin that only reads: about 130 ADSP-BF52x
registers, twice, 300 main passes apart, after the screen has been up a
while. From 0.2 it also reads the DMA descriptor loop and counts lit pixels
per line of the frame. Every memory read is range-checked. Its only write is
`mods/jimregs/regs.txt`. Results are in `local/emu-runs/device/regs-stock-a*.txt`.

**Result.** Two boots gave the same values.

- Clocks: `PLL_CTL` 0x2000, `PLL_DIV` 5, `PLL_STAT` 0xA2 (locked): 400 MHz
  core, 80 MHz system clock, as TE-BOOT sets. `SYSCFG` 0x32 (cycle counter
  on). `WDOG_CTL` 0x0AD0 (disabled). SDRAM controller enabled.
- PPI: `PPI_CONTROL` 0xB81F, that is:
  - enabled, output, transfer type 3;
  - port configuration 1, more than one frame sync;
  - 16-bit data, frame sync polarity inverted.

  `PPI_COUNT` 239 (240 samples a line), `PPI_DELAY` 29, `PPI_FRAME` 0.
- Timers:
  - 0: `0x02B9` (PWM, counting the PPI clock), period 270, width 30. The line
    sync: 240 samples, 29 of delay and one more.
  - 1: `0x02B9`, period 90,180 (270 × 334), width 2,160 (8 lines). The frame
    sync.
  - 7: `0x020D`, period 21, width 3. The PPI clock, 80 MHz / 21 ≈ 3.8 MHz:
    about 14 kHz lines and 42 Hz frames.
  - `TIMER_ENABLE` 0x83.
- DMA channel 0: `0x74B5`, that is:
  - large descriptor list, NDSIZE 4;
  - interrupt on completion, synchronised, 2D, 16-bit, enabled.

  X 240 (modify 2), Y 334 (modify 34): a 512-byte line stride. One
  descriptor at `0xFF80193C` pointing to itself, start `0x03000000`, while
  the channel was reading `0x02000000`: two frame buffers, swapped by the
  descriptor's address.
- Pins:
  - `PORTF_FER` 0xFFFF, `PORTF_MUX` 0x1000;
  - `PORTG_FER` 0x8FFC: PG2-PG11 and PG15 handed to peripherals, among them
    every pin TE-BOOT's panel bus uses;
  - `PORTG_MUX` 0x550, `PORTH_MUX` 0x000C;
  - `PORTGIO` 0x0002: PG14 low;
  - PH8 high, PH9 an output, low.
- Frame: content from line 0, lit pixels from x about 2 onwards, RGB565 as
  plain 16-bit words (samples 0x05CE, 0x18E4).

**What it means.** On this unit the stock firmware runs the panel as an RGB
video panel: the CPU scans the whole picture continuously, with line and
frame syncs. TE-BOOT's variant A path, which JimOS replays, instead writes
into the panel's own memory over an 8-bit bus, one frame per memory-write
command. Both are modes such controllers offer. op1emu and Hundekraft model
only TE-BOOT's. This does not yet say why the replayed TE-BOOT path fails,
but it gives the set-up that runs on this unit every day. What is still
missing is the panel's start-up commands that select RGB mode: they happen
at boot, before any plugin runs.

## E24: TE-BOOT's Samsung panel path (2026-11-29, static analysis)

**Question.** Why does TE-BOOT's panel-A traffic, replayed exactly, do
nothing on a unit where TE-BOOT itself works? E23 showed that the stock
firmware drives this panel as an RGB video panel.

**Method.** Both programs disassembled with `bfin-elf-objdump`, read to
understand, not copied:

- the stock application's SDRAM code (plaintext; only its L1 blocks are
  encrypted);
- TE-BOOT's L1 and SDRAM code, which is not encrypted.

Functions were located through their assert strings
(`..\src\bf\RGB.cpp`, `SPI.cpp`, `samsung.cpp`, `cmel.cpp`).

**The stock firmware's panel start-up** (`0x019617E4`):

1. The RGB stream (`0x01A2FDC4`): timers 7, 0 and 1 and the PPI with exactly
   the values E23 read on the device, then the self-looping DMA descriptor.
2. Expander 0x20 register 0x15 bit 3 low, 1 ms, high: the reset pulse.
3. SPI, 18 bytes.
4. 20 ms, an enable, 80 ms.
5. Bit 5 high: the panel's supply.
6. 32 ms, then SPI, 57 + 9 bytes.
7. Poll until ready.

The SPI controller runs as master, 8-bit, `SPI_BAUD` 40 (1 MHz), on PG2-PG4
(`PORTG_FER |= 0x1C`, mux 2). The panel's chip select is PH8, a GPIO that
INIT leaves high. Transfers are interrupt-driven (SIC interrupt 21 to IVG8),
in 3-byte packets (`SPI.cpp`: `length % 3 == 0`).

**TE-BOOT has the same path** (`0xFFA0782C`), with its tables in L1 data A,
readable in the file. Samsung-style 16-bit register writes, `70 00 rr`
(index) then `72 hh ll` (data):

- after reset: R02 = 0x0192, R03 = 0x0130, R10 = 0x0000;
- after the supply: gamma R70-R78 (`2580 2780 3380 1D18 1F11 2419 1A14 211A
  2013`), then R22;
- last: R05 = 0x0001 (display on), R22.

There is a second gamma set, a per-unit calibration file
(`/yaffs2/samsung.dat`), and a power-down (R05 = 0, R10 = 1).

**How TE-BOOT chooses** (`0xF4E6`-`0xF5AE`): `0xFFA061F4` reads the embedded
codec's register 0 over I²C (device 0x1A).

- If the read fails or gives 0, a flag is set and TE-BOOT takes the
  parallel-bus family (default, A, B, C2, chosen by the panel probes of
  E16/E17).
- Otherwise it takes the Samsung path: the RGB set-up, then `0xFFA0782C`.

On a BF524C the codec's register 0 resets to 0x097. op1emu's dummy device
at 0x1A answers 0 (its source calls the flag "is_not_display_flip"), so
every TE-BOOT trace here followed the parallel family.

**Consequence.** The test unit's panel is the Samsung one. Its menu
geometry matched variant A's because both are 320-pixel panels. E19-E22
replayed another panel's path: harmless (its I²C steps are the same power
and reset pins, and its bus words fell on lines the panel uses as SPI, with
its chip select, PH8, never driven), but it could never work.

**Next.**

- op1emu: the codec answering its reset value, an SPI controller (registers,
  transfer completion, interrupt 21) and an SPI trace, so TE-BOOT's Samsung
  path can be traced and replayed as its other paths were.
- The panel identification in SAFETY.md S8 must cover the Samsung path:
  TE-BOOT chooses by the codec, not by a panel probe.

## E25: TE-BOOT's Samsung path in op1emu (2026-11-29)

**Method.** op1emu patches:

- 0012: the codec at 0x1A answers `OP1EMU_CODEC_READ` (0x97, a BF524C's
  reset value for register 0), and an SPI controller (master, transfers
  complete at once, interrupt 21);
- 0013: continuous RGB frames are displayed.

Stock TE-BOOT v2.30, host-loaded, traced with all four traces:
`local/emu-runs/pins-teboot-samsung/`.

**Result.** TE-BOOT takes the Samsung path. In order:

1. Expander 0x20 set up for this board: `0C`=03, `15`=08, IODIRA `CF`
   (port A bits 4 and 5 outputs), IODIRB `D0`; the other expanders as on the
   other path; then power manager `09 02 00`, expander `26 01 7F`, `09 02 03`.
2. Timer 7 (`0x20D`, period 21, width 3) and PG5/PG6/PG11 to their functions
   (`PORTG_FER` 0x860, mux 0x400).
3. Timers 0 (period 270, width 30) and 1 (period 90,180, width 2,160), both
   `0x2B9`; `PORTF_FER` 0xFFFF, `PORTF_MUX` 0x1000.
4. PPI delay 29, count 239, frame 0, control 0xB81E.
5. Reset: `20 15 00`, about 1 ms, `20 15 08`.
6. SPI: `SPI_CTL` 0x400, `PORTG_FER` 0x87C (PG2-PG4 to SPI), mux 0x402,
   `SPI_BAUD` 0x28, `SPI_CTL` 0x1C08, then 0x1008.
7. Three packets: R02=0192, R03=0130, R10=0000. Each packet is `SPI_CTL`
   0x5008, 3 bytes, 0x1008. The chip select is expander 0x20 port A bit 5,
   active low, written over I²C between packets (`20 14 20` / `20 14 00`).
8. The video stream starts: DMA 0x74B5, timer 7, then timers 0 and 1, PPI
   0x381F. All values equal what the stock firmware runs on the unit (E23).
9. 80 ms; panel supply on, `20 15 28`; 32 ms.
10. Gamma R70-R78, R22, R05=0001 (display on), R22.
11. Chip select released, the amplifier (0x58) set up, IODIRA back to `DF`.

The menu (`local/panel-analysis/teboot-menu-samsung.png`, 240 x 334 lines)
lists "shift + 4. Flip Display", which the parallel-bus panels' menus do not
have.

**Next.** The codec read also decides INIT's I²C start-up (TE-BOOT's own
start-up here has the Samsung values), so the real boot path must be traced
with the codec answering too. Then JimOS can follow this path:

- a Samsung script with SPI packet steps;
- a guarded SPI driver;
- allowlist entries for this path's I²C writes;
- SAFETY.md S8 choosing the path by the codec, as TE-BOOT does.

## E26: JimOS on the Samsung panel path (2026-11-29)

**The test unit's menu.** The owner's photo of TE-BOOT's menu has "1. Upload
firmware", "2. Function test", 7 and 8: no "shift + 2/3/4" lines. TE-BOOT
picks the short menu when a byte in its data says the unit passed its
factory tests (`0xFF802E55`); only the long menu lists "Flip Display", and
only on the codec-chosen path (`0xFF802894` clear). So the menu cannot tell
the panels apart, and the menu comparison of E17/E19 had matched the wrong
one: A's and the Samsung panel's menus look alike. The panel is the Samsung
one by E23, the stock firmware's own set-up read on the unit.

**INIT on a Samsung board.** It reads the codec too (traced with
`OP1EMU_CODEC_READ=97` on the real boot path) and sets expander 0x20 up for
that board: `0C`=03, `15`=08, IODIRA `CF`, IODIRB `D0`. Every earlier image
then rewrote those registers to the other board's values, among them IODIRA
`EF`, which turned the panel's chip select (port A bit 5) back into an input.

**Changes.**

- `panel_script.py`:
  - INIT's Samsung start-up variant;
  - SPI packets from the register trace (`SPI_TDBR` stores, three to a
    packet);
  - `generate ... SAMSUNG`: the script from TE-BOOT's trace (P3, 168 steps):
    its I²C writes after the start-up, PH9 low, `RGB_TIMERS`, `SPI_PINS`, the
    `SPI` packets, `RGB_START`, and the pauses;
  - a `none` check.
- `panel_sequence.def`: the SAMSUNG script and its four new steps.
- `twi_allowlist.def`: five E25 entries for expander 0x20 (chip select,
  directions, pull-ups).
- `check_safety.py`:
  - the SPI controller is protected;
  - SPI packets must start 0x70 or 0x72 and come after `SPI_PINS`;
  - the SAMSUNG script must start the video and has no parallel-bus steps;
  - 46 self-test cases.
- `twi.c`: `jim_op1_twi_read_codec`, the board check, read as TE-BOOT reads
  it.
- `panel.c`:
  - reads the codec first; nonzero plays SAMSUNG;
  - the four steps, each as TE-BOOT does it (an SPI packet: SPE on, each byte
    to `SPI_TDBR` and started by reading `SPI_RDBR`, waiting for RXS; SPE off
    before the last read);
  - the video's DMA from a descriptor that loops to itself, with its
    interrupt left masked.
- `op1_display`: the Samsung screen, 320 x 160 of a 334 x 256-pixel-line
  frame, streamed continuously.
- `diag_panel.c`: draws first, then plays the script, so its screen shows
  from `RGB_START` on. It shows the codec's answer, ID BY CODEC or BY OWNER,
  the steps and the PLL.
- The script table moved to L1 data bank A (bank B was full).

**Result (op1emu).** `emu-panel-check.sh`:

- Samsung: 156 steps, the same as TE-BOOT's, never sooner, and 27 timer, PPI
  and DMA values the same;
- A: 84 steps and 24 values, the same as before;
- default, B and C2: stopped at the probe.

The hello image shows on the emulated Samsung panel. The diagnostic
(`PANELDG.OP1`, `--confirmed S`) passes its gate:

- Samsung: the same 156 steps and 27 values, showing "CODEC 9797 00", "ID BY
  CODEC", "S 168";
- boards whose codec answers 0: no panel traffic at all.

**E26 result (2026-11-29).** Power-on: white for about 3 s, then black, no
text. Power-off: white for about 3 s. The same as E19-E22.

## E27: Does JimOS run on the unit at all? (2026-11-29, pending the hardware run)

**Why.** Six hardware runs on two different panel paths (A's parallel bus,
the Samsung panel's SPI and RGB video), with and without the PLL set-up, all
looked the same: white for a few seconds at power-on, then black. In op1emu
each of them played exactly TE-BOOT's traffic. Nothing so far shows that the
image runs on the unit: the white and the black could both come from INIT and
the hardware, with JimOS hanging early or never starting.

**Checked, not the cause (op1emu traces).** INIT sets up the SDRAM
controller (`EBIU_SDRRC` 0x26B, `EBIU_SDBCTL` 0x25, `EBIU_SDGCTL`
0xC49111C9) before block 4, as on TE-BOOT's own path, so the frame buffer at
0x02000000 is usable; the stock application loads straight into SDRAM with
no set-up of its own, which needs the same. TE-BOOT changes the PLL with the
SDRAM running too. No watchdog is started.

**The image.** `jimos-diag-live`: the panel diagnostic built with
`JIM_DIAG_HOLD_MS=20000`. It first waits 20 s by the cycle counter (8
billion cycles: longer at the boot clocks), writing no register at all, then
runs as `PANELDG.OP1`. Gated `--confirmed S` with `JIM_GATE_RUN_MS=40000`
(the gate's quiet runs must outlast the wait to see the codec read: they do,
and stop there with no panel traffic); Samsung: 156 steps and 27 values the
same as TE-BOOT's, the screen as `PANELDG.OP1`'s.

**Reading the result.**

| Seen | Meaning |
|---|---|
| white for 20 s or more, then a change (black, or the screen) | JimOS runs; the earlier black came from its own script, so the fault is in the panel set-up on hardware |
| white about 3 s, then black, as before | the white and black are not JimOS's doing; it may not be running |
| white, never changing | JimOS never starts, or hangs in the wait |

**E27 result (2026-11-29, timed by the owner with a stopwatch).** Black for
54 s, then white for about 5 s, then black.

- **JimOS runs.** The white waits for the image, so it is the image's own
  panel power-up (expander 0x26 and the supply at 0x09, 20-61 ms into the
  script), in this run and every earlier one.
- **The boot clock.** 8 billion cycles in about 54 s: a core clock of about
  150 MHz before `jim_op1_clocks_as_te_boot`. E20-E22's "15-30 times slower"
  was wrong: those timings were counted, not measured.
- **The black is not a step.** At 400 MHz the whole Samsung script takes
  0.32 s in op1emu, and a failed I²C transfer times out in 2 ms. After the
  script the image only idles while the DMA streams the frame. So the black
  about 5 s later comes from the hardware (the panel, its supply, or a reset
  op1emu does not model), not from a script step. TE's code has no watchdog
  service; its only watchdog use is a deliberate reboot.
- **The screen never shows the frame.** The panel lit but took neither the
  SPI set-up nor the video, or took them and showed nothing.

**E27, the white does not return (2026-11-29).** Left on for 3 minutes:
black 0:00-0:54, white 0:54-1:00, then black to 3:00. No reset loop: the
image is still running (or stopped) after the black; the panel or its
supply goes dark by itself.

## E28: Which step lights the panel, and which darkens it? (2026-11-29, pending the hardware run)

**Two differences from TE-BOOT** that the compare did not see, because it
only looked for pin changes TE-BOOT never made, not ones it made that the
image did not:

- **`PORTH_MUX`.** TE-BOOT sets port H's multiplexer to 0x00CC, then
  `PORTH_FER` to 0xFCFF, right after its 41 ms pause and before powering the
  panel's supply (E23: the stock firmware leaves 0x000C). The image never
  wrote it, leaving 0, so port H's peripheral pins (INIT already hands most of
  them to peripherals, `PORTH_FER` 0xFCFF) carried the wrong functions. New
  step `JIM_PANEL_PORTH_PINS(0x00CC, 0xFCFF)`, generated from the trace, only
  that value allowed (`check_safety.py`, two self-test cases). The compare
  now also lists TE-BOOT's port H multiplexer write as a step, and checks
  every pin multiplexer ends as TE-BOOT leaves it. With the new compare, the
  E26 image fails: "step 57: TE-BOOT 'PH PINS 00CC FCFF'", "0xFFC03218 ends
  0x0000, TE-BOOT left it 0x00CC".
- **The video's frame-done status.** TE-BOOT's DMA 0 interrupt handler, after
  the script, only writes 1 to `DMA0_IRQ_STATUS` after every frame (2,578
  times in 2.8 s of its trace). The image left the interrupt masked and the
  status set. `jim_op1_panel_video_service()` clears it; the diagnostic and
  hello call it in their final loop.

**Slow motion.** `jim_op1_panel_slow_motion(ms)` adds `ms` to every pause of
the script, so every step comes only later than TE-BOOT's.
`jimos-diag-slow` (`SLOWDG.OP1`) adds 8 s. In op1emu, from the script's
start (about 1 s after power-on):

| Time | Steps |
|---|---|
| 0 s | expander set-up (53 I²C writes) |
| 8 s | PH9 low; supply 0x09 register 2 = 0 |
| 16 s | port H multiplexer; expander 0x26 register 1 = 0x7F; supply 0x09 register 2 = 3 |
| 24 s | video timers, PPI configured; expander 0x20 register 0x15 = 0 |
| 32 s | expander 0x20 register 0x15 = 0x08 |
| 40 s | SPI pins; R02, R03, R10 over SPI |
| 48 s | the video starts |
| 56 s | expander 0x20 register 0x15 = 0x28 |
| 64 s | gamma R70-R78, R22, R05 = 1 (display on); 0x58 registers 1-4 |
| 72 s | 0x58 registers 5-7 and 1; expander 0x20 IODIRA = 0xDF |

`PANELDG.OP1` (normal speed) has the same two changes. Both gated
`--confirmed S` (the slow one with `JIM_GATE_RUN_MS=90000`): Samsung 157
steps and 27 display values the same as TE-BOOT's; boards whose codec answers
0, no panel traffic.

**E28 result (2026-11-29, stopwatch).** Black 0:00-0:56, white 0:56-1:02,
black to 1:45.

- **What lights it.** At 56.3 s the script sets expander 0x20 register 0x15
  (MCP23017 output latch B) to 0x28: bit 5 comes on (bit 3 was already on
  from 32 s). That is the step that turns the panel white, in this run and in
  every earlier one (E27: 0.27 s after the hold, matching its 54 s).
- **What darkens it.** About 6 s after that, every time (E27: 6 s; E19-E22:
  "3-5 s", counted). Nothing in the script happens then: display-on (R05)
  comes at 64.3 s, after the black. A fixed time after the panel lights,
  independent of the script, points at the hardware: the panel or its supply
  shutting down (for instance an over-current or fault timer while the
  panel, not set up, shows full white).
- **What never shows.** The SPI set-up at 40 s came before the white, and
  the white showed no sign of it. The video started at 48 s. Neither the
  port H multiplexer nor clearing the frame-done status changed anything.
  The SPI packets themselves completed: each waits for the controller's
  receive flag with a 1 ms timeout, and a timeout stops the script, which
  would have stopped it before the white.

## E29: What does the unit's codec answer? (2026-11-29, pending the hardware run)

**Why.** Every run since E26 played the SAMSUNG script with the owner's
confirmation, which also plays it when the codec read fails. TE-BOOT chooses
the Samsung path only when the codec answers nonzero. E23 shows the stock
firmware driving RGB video, but a parallel-bus panel can also be put in an
RGB mode, so E23 alone does not prove the board is the Samsung one. Nothing
yet shows what this unit's codec answers.

**The image.** `jimos-diag-codec`: `PANELDG.OP1` with
`jim_op1_panel_codec_signal`: after the codec read, when the SAMSUNG script
is chosen, it pauses 10 s if the read answered nonzero and 30 s if the read
failed. A codec answering 0 stops the script (`--confirmed S`, S8), so the
panel never lights. In op1emu (codec answering 0x9797) the white step comes
10.3 s after the read; gated `--confirmed S` with `JIM_GATE_RUN_MS=40000`.

| The panel lights at | The codec |
|---|---|
| about 10 s | answered nonzero: TE-BOOT's Samsung board |
| about 30 s | did not answer (the read failed) |
| never | answered 0: TE-BOOT's parallel-bus family |

**E29 result (2026-11-29, stopwatch).** Black 0:00-0:10, white 0:10-0:16,
black to 1:30. The codec answered nonzero: TE-BOOT, on this unit, takes the
Samsung path, and so does the image, on the codec's word, not only the
owner's. The ~6 s from white to black again.

**Then, in op1emu, everything TE-BOOT leaves set against what the image
leaves** (last value of every register stored, whole runs): the differences
are caches and their CPLBs, interrupt routing and masks (TE-BOOT takes the
video DMA's interrupt; the image polls), DMA channels 1-4's peripheral map
and channel 3 (NAND), the NAND controller, and PG0's interrupt and port G's
hysteresis bit. Nothing on the panel's pins, SPI, timers, PPI or video DMA.
TE-BOOT's I²C writes during the panel set-up depend on no value it reads (its
only reads there: the expander's GPIO, and 0x58 register 0 before writing
0x58, which looks like the speaker amplifier). TE-BOOT's SPI stores are the
image's, including mode 0 (`SPI_CTL` 0x5008).

So, as far as op1emu can show, the image does what TE-BOOT does, and on the
unit the panel lights (power) but shows neither the set-up nor the video.
What op1emu cannot show is the electrical side: the SPI and chip-select
waveforms at the panel, and the video's clock and syncs.

## E30: A diagnostic channel over USB (2026-11-29; hardware run 2026-11-30)

**Why.** Every hardware result so far was the owner timing a white screen.
The OP-1's USB port can carry a report instead: a device enumerates on any
computer with no driver, and its string descriptors are shown as they are
(macOS: `system_profiler SPUSBDataType`).

**TE-BOOT's USB, traced.** op1emu serves the USB port over USB/IP (port
3240). `tools/usbip_read.py` (new, standard library only) attaches and reads
the descriptors as a host enumerating would. On TE-BOOT's upload mode
(`local/emu-runs/usb-teboot`, key `t1` in the menu) it reads "OP-1 Disk"
(2367:0002, mass storage), and the register trace shows all of TE-BOOT's USB
set-up: `USB_GLOBINTR` 7, `USB_GLOBAL_CTL` 1, `USB_POWER` 0x20 then 0x60
(high speed, soft connect), `USB_INTRUSBE` 0x27, `USB_INTRTXE` 1,
`USB_INTRRXE` 0, interrupt flags cleared, EP0's packet size 64. No PHY or
USB clock register is written: the reset values serve. Each control request:
`USB_INTRTX` = 1 (write 1 to clear), `CSR0` = 0x41, EP0's TX count, the
reply into the FIFO 16 bits at a time, `CSR0` = 0x0A.

**The driver.** `platform/op1/src/usb.c` (`op1_usb.h`): the same set-up at
full speed (high speed off, so no host asks for a device qualifier), polled.
EP0 as TE-BOOT answers it, in 64-byte packets; GET_DESCRIPTOR (device,
configuration, strings), SET_ADDRESS (applied after the status stage),
SET_CONFIGURATION, GET_CONFIGURATION, GET_STATUS, SET_INTERFACE, the
features; anything else stalled. Device 1209:0001 (pid.codes' test id),
vendor-specific, one interface, no endpoints but EP0. Five strings of up to
60 characters, set before connecting.

**The image.** `jimos-diag-usb` (`USBDG.OP1`): `PANELDG.OP1`, then, whether
the script played or stopped, the report:

| String | Holds |
|---|---|
| serial | `S<script><variant> C<codec> R<read status> O<by owner> N<steps> T<I2C failures>` |
| configuration | `SPI <packets> OR <bytes received, OR-ed> AND <AND-ed> LAST <the last packet's 3> STAT <SPI_STAT>` |
| interface | `PLL <PLL_CTL found> <PLL_DIV found> <PLL_STAT>` |

The SPI bytes cost no new traffic: the driver always read `SPI_RDBR` for each
byte; it now keeps what it read. On the unit they show whether the panel's
data-out line reaches the processor, and its level.

**Result (op1emu).** Through the real boot path (boot ROM, INIT, the image
from NAND): with the codec answering 0x9797, "SS- C9797 R0 O0 N169 T0",
"SPI 28 OR 00 AND 00 LAST 000000 STAT 0021" (op1emu's SPI receives zeros),
"PLL 0000 0000 0000" (op1emu does not model the PLL); with the codec
answering 0, "SD? C0000 R0 O0 N0 T0" and no SPI. Gated `--confirmed S`: 157
steps and 27 display values the same as TE-BOOT's.

**Result (device, 2026-11-30).** Installed with TE-BOOT, powered on without
COM, USB cable to a Mac.

- **The panel shows the image's frame**, for the first time on this unit:
  the diagnostic text ("PANEL DIAG S", the codec, "BY CODEC S 169", the
  PLL), in colour, and it stays on (no dark after 6 s). It is shifted
  sideways and wraps: the frame's left border (x = 0, line 333) shows near
  the panel's right edge, after a black band about as wide as the 14 unused
  lines (0-13); the left of the panel shows x of about 13 onwards. So the
  panel's first visible line is not the frame's line 333 but one about 13
  lines on: a cyclic shift of the lines, as when the PPI's first line is
  not the line the panel counts from.
- **USB enumerates** at full speed (1209:0001, "JimOS diagnostics E30"),
  read with macOS's registry and libusb's string read (standard requests
  only):
  - serial `SS- C9700 R0 O0 N169 T0`: Samsung script by the codec's answer
    (0x9700, read OK), all 169 steps, no I²C failure;
  - configuration `SPI 28 OR FF AND FF LAST FFFFFF STAT 0020`: 28 packets,
    every byte received 0xFF: during writes nothing drives the SPI's data-in
    line low (a panel drives its data out only when read, if it is wired);
  - interface `PLL 2000 0005 00A2`: as the boot ROM and INIT left them,
    `PLL_CTL` 0x2000 (multiplier 16), `PLL_DIV` 0x0005, `PLL_STAT` 0x00A2.
- **Why now.** This image is `PANELDG.OP1` (E28's port H multiplexer and
  frame-done status, at TE-BOOT's timing) plus the USB report after the
  script. Every hardware run since E28 was a slowed (E28) or delayed (E29)
  variant; `PANELDG.OP1` with E28's changes at normal timing had not run on
  the unit. The likeliest fix is E28's port H multiplexer; the ~6 s dark in
  E28 and E29 then belongs to those variants' pauses. Not yet proved: the
  next runs repeat it and check the shift.

## E31: Which part of the video frame does the panel show? (2026-11-30)

**Why.** In E30 the panel showed the image's frame shifted sideways and
wrapping, the same on every boot (owner, three boots), and the colour bars
at the bottom of the 320 x 160 window did not show: the panel's window into
the 334 x 240 video frame is not where `op1_display` assumes (x = 0 at the
last line, y = 0 at each line's first pixel). TE-BOOT's menu on the unit
(owner's earlier photo) also starts well inside the panel's left edge, while
in op1emu it starts at pixel 3: TE-BOOT's start of the video is the image's
(same register values, same order, no gap: `rgb_start`), so the window is
the panel's, not a race.

**The image.** `jimos-diag-ruler` (`RULERDG.OP1`): `USBDG.OP1` (product
string "JimOS diagnostics E31") drawing, instead of its text, a ruler over
the whole frame: a grid line every 10 pixels (every 50 white), x labelled
every 20 in yellow on three rows, y every 20 in cyan on three columns, x
320-333 tinted blue and y 160-239 red, the frame's first line (x = 333)
magenta. Gated `--confirmed S`: 157 steps and 27 display values the same as
TE-BOOT's.

**Result (device, 2026-11-30, one photo, grid 3.45 photo pixels a frame
pixel).** The panel shows about 320 x 150 of the frame:

- columns from x of about 21 (the label "20", at x 22, is the first thing
  at the left edge; the x = 20 grid line is not there) to the magenta
  first line (x = 333) and about 6 more past it;
- rows from about y = -31 (red-tinted, so samples 209-239: the end of the
  line sent before) to about y = 118.

So the panel's window starts about 21 lines into the frame and about 31
samples before each line's first, the same on every boot, and TE-BOOT's
menu sits in it the same way (its text, at pixel 3 of the frame, starts well
inside the panel's left and top edges). The timing is TE-BOOT's (S8), so
JimOS will move its drawing window, not the timing. Not exact enough to
draw a border on: E32.

## E32: The panel's window to the pixel (2026-11-30)

`RULER2.OP1` (`jimos-diag-ruler`, product "JimOS diagnostics E32"): E31's
ruler plus sawteeth whose length is the pixel's last digit: at every column
x a green tooth 3 x (x mod 10 + 1) rows tall (at y 30 and y 208), at every
row y a magenta tooth 3 x (y mod 10 + 1) columns long (at x 150 and 250).
The first tooth inside each edge of the panel, with the grid's tens, gives
the edge's pixel. Gated `--confirmed S`.

**Result (device, 2026-11-30, one photo, the panel's pixels resolved).**

- **Columns.** The first column at the left edge is x = 21 (its tooth 6
  rows; the grey x = 30 line 9 columns on). After the magenta first line
  (x = 333) the teeth go on for about 7 columns, x = 0-6 (label "0" after
  "32"): the window is 320 columns, x 21 to 340, wrapping at 334. In time,
  the panel's first visible line is frame line 327, 7 lines before the DMA's
  frame start; frame lines 313-326 (x 7-20) are its vertical blanking.
- **Rows.** The bottom 130 rows show samples 0-129 (y = 0 grid line right
  under the band; y = 120's labels cut at the bottom). Above them, 30 rows
  (29.6 measured) show one colour per column: the line's last sample (y =
  239): red tint, the grid's vertical lines, the magenta tooth full length
  (239 mod 10 = 9: 30 columns), no green tooth, no label. That is the PPI
  holding its last output through the line sync (timer 0 width 30) and the
  delay (`PPI_DELAY` 29): the panel shows the first 160 PPI clocks after the
  line sync starts, the data comes 30 clocks in.
- **Not mirrored**: the teeth and text run as in op1emu.
- Reflections of the panel in the bezel (left and right of the screen) are
  not pixels.

So with TE-BOOT's timing a picture is 320 x 130, under a 30-row band that
can only repeat each column's last sample. TE-BOOT lives with it (its menu's
lower lines, below sample 130, do not show on the unit). Using all 160 rows
needs the data to start at the line sync (`PPI_DELAY` 0 instead of 29), a
change to TE-BOOT's display values: SAFETY.md S8, the owner's decision.

## E33: All 160 rows, and which pin is the power switch (2026-11-30)

**All 160 rows.** The owner allowed one display value to differ from
TE-BOOT's (SAFETY.md S8): `PPI_DELAY` 0 instead of 29, so the PPI drives
each line's samples from the line sync on. Expected: the panel's 160 rows
show samples 0-159 (E32: it shows the first 160 PPI clocks after the line
sync). `tools/panel_script.py display` expects exactly this value in place
of TE-BOOT's.

**The power switch.** With USB connected the unit runs whatever the switch
says (USB powers it; the switch cuts only the battery, S7 item 4), so the
owner cannot power-cycle into TE-BOOT with USB in. The stock firmware's
strings name a battery controller, charger and VBUS status and a "poweroff
mode". Its only GPIO input is PG0 (E23 snapshot: `PORTGIO_INEN` 0x0001,
PG0 reading 0 with the switch on), and TE-BOOT sets PG0 up as an
edge-triggered interrupt (op1emu trace: `PORTGIO_INEN` 1, `POLAR` 1, `EDGE`
1, `MASKA` 1). The likeliest power switch.

**The image.** `RULER3.OP1` (`jimos-diag-ruler`, product "JimOS diagnostics
E33"): the E32 ruler with `PPI_DELAY` 0, and a vendor request (device to
host, request 1) that answers the GPIO ports' levels, input enables and
directions and the cycle counter, turning on PG0's input buffer first as
TE-BOOT and the stock firmware have it (`jim_op1_panel_pins`, in the panel
driver). `usb.c` gains vendor device-to-host requests, if the image
handles them; nothing goes from host to device. `tools/op1_usb.py` (new,
libusb) reads the strings and, with `--watch`, prints each change of the
pins while the owner moves the switch; `tools/usbip_read.py --pins` reads the
same in op1emu.

**Result (op1emu).** Through the boot ROM path: "pins: F 0000 G 0000 H
0100 INEN 0000 0001 0000 DIR G 4000 H 0300". Gated `--confirmed S`: 157
steps, 27 display values, the same as TE-BOOT's but `PPI_DELAY` 0.

**Result (device, 2026-11-30).**

- **All 160 rows.** The y = 0 grid line is at the panel's top edge, y 140's
  labels near the bottom and the red tint (y 160) just under the last row:
  the panel shows samples 0-159. With E32's columns, the panel's window is
  x 21-340 (mod 334), y 0-159.
- **PG0 is not the switch.** Polled every 0.1 s over USB through seven
  moves of the switch, PG0 read 0 throughout (the watch then lost the
  device once; see below). TE-BOOT's disassembly says what PG0 is: its
  port G interrupt handler (L1 code at 0xFFA005E6), on PG0 set, queues an
  I²C read of two bytes from device 0x22 register 0x12 (an MCP23017's
  GPIOA/B, the key expander), masks PG0 and clears it; the read's callback
  (0xFFA00BEC) decodes bits 0-3 as four keys and bits 4-15 as the rest, and
  reads again until the inputs settle. PG0 is the key expander's interrupt.
- **The switch with USB in.** In TE-BOOT, menu and upload mode alike (USB
  enumerated as the disk), moving the switch off turns the unit off, and USB
  power then boots it again (into JimOS). With JimOS (`RULER3.OP1`) running
  and enumerated, moving it off changed nothing on the screen and the device
  stayed on the bus (presence polled every 0.2 s). So TE-BOOT's state lets
  the switch cut power and JimOS's does not; what differs is not yet known.

## E34: A restart over USB (2026-11-30)

**Why.** E33: with USB powering the unit, the power switch does not turn
JimOS off, so the owner cannot power-cycle into TE-BOOT during experiments
without unplugging USB. The owner chose a restart over USB (SAFETY.md S5's
one exception).

**The image.** `RULER4.OP1`: `RULER3.OP1` (product "JimOS diagnostics
E34") answering the restart request: vendor, host to device, no data,
request 2, value 0x7E57 (`usb.c`). Acknowledged at once; the image polls
USB 50 ms more (the status stage), then `jim_op1_restart()` (new,
`restart.c`): interrupts off, watchdog disabled, count 0x100 system clocks,
enabled with its reset event. A watchdog reset resets core and system; the
boot ROM boots as at power-on (`SYSCR` boot code 0, as the boot path leaves
it), so INIT runs, and with COM held opens TE-BOOT's menu.
`tools/op1_usb.py --reboot` sends it on the Mac; `tools/usbip_read.py
--reboot` in op1emu.

**Result (op1emu).** Request acknowledged (status 0); the image then wrote
`WDOG_CTL` 0x0AD0, `WDOG_CNT` 0x100, `WDOG_CTL` 0. op1emu does not model
the watchdog, so the reset itself is the device's to show. Gated
`--confirmed S`.

**Result (device, 2026-11-30).** `RULER4.OP1` running, USB in, the switch
on, COM held. `tools/op1_usb.py --reboot`: acknowledged, and the device left
the bus within 0.5 s.

- First try: a boot screen for about a second, then JimOS again (COM not
  taken as held; not yet known why: the press's timing against INIT's key
  read is the likeliest).
- Second try: TE-BOOT's menu.

So the watchdog restart works on the unit and runs the whole boot path.
While USB powers the unit, `--reboot` with COM held is the way into
TE-BOOT; if COM is not seen, send it again.

## E35: JimOS in the panel's window (2026-11-30)

**The window.** `jim_op1_screen` gains `first`, the frame line that holds
screen column 0: a pixel's line is `first - x`, plus the frame's lines if
that is negative. 'D' and 'A' keep `lines - 1` (as before). 'S' is 312: the
panel shows frame columns 21-340 mod 334 (E32), that is lines 312 down to
0, then 333 down to 327; and rows 0-159, the line's first 160 samples
(`PPI_DELAY` 0, E33). Every image drawing through `jim_op1_display_pixel`
now draws where the panel shows.

**The main image.** `jimos-emu-hello` (`JIMOS.OP1`): the screen's edges are
drawn one pixel wide in four colours (left yellow, right magenta, top cyan,
bottom green); then it serves USB ("JimOS", serial "S<script> <hash>") with
the restart request (`jim_op1_usb_service`, now in `usb.c`, shared with the
diagnostic), and the Samsung video.

**Result (op1emu).** The whole-frame screenshot has the yellow edge at frame
column 21 and the magenta one at column 6, past the wrap; the golden hash in
green. Over USB/IP: "JimOS", serial "SS 327F3EA7"; the restart request
acknowledged and the watchdog armed. Gated (no owner confirmation: the codec
chooses the Samsung script): Samsung 157 steps, 27 display values the same
as TE-BOOT's but `PPI_DELAY` 0; every other variant as before.

**Result (device, 2026-11-30, photo).** The test screen sits in the panel:
"JIMOS", the golden hash `327F3EA7` in green, 53,575 cycles a block (op1emu
49,761; device code and SDRAM, not comparable as a benchmark), the bars. The
magenta right edge shows its whole height, the cyan top edge meets it. The
yellow left edge does not show anywhere, not even over the white bar it is
drawn on: screen column 0 (line 312, ruler x 21) is outside the panel; E32's
sawtooth reading was one column early. The bottom (green) edge cannot be
told in this photo (the bezel at an angle).

**Then.** `first` 311: the window is ruler x 22-341 (mod 334). `JIMOS.OP1`
rebuilt, gated, released; its photo should show all four edges.

**Result with `first` 311 (device, 2026-11-30, photo and the owner's
eye).** The left edge (yellow) shows its whole height, the top (cyan) its
whole width. The right edge (magenta, column 319) is lit, its whole height
in the photo, but sits under the bezel: not seen in normal viewing. The
bottom row (159, green) does not show, by eye up close: either the panel does
not light it or the bezel covers it. Row 0 shows, so the window is not
shifted down.

So JimOS's screen is 320 x 160 to draw into (`jim_op1_display_screen('S')`),
with screen column 0 at frame line 311; for anything that must be seen,
column 319 and row 159 are not to be relied on.

**The restart, in practice.** With COM held, `--reboot` opened TE-BOOT's
menu only now and then (once in two tries in E34, once in about seven here);
the other times JimOS came back. The owner then found the cause: COM let go
too soon. Held for several seconds after the request, through the restart
and INIT's start, it opens the menu at once (next try, first time).


## E36: The JimOS core behind a hardware layer, in a simulator and on the Blackfin (2026-11-30)

**Question.** Can one core run unchanged in a headless simulator on the Mac
and on the OP-1's processor, so that most work can be done and tested
without hardware (developer-experience.md, ADR 0006)?

**Built.**

- `core/gfx` holds the drawing; the 5x7 font moved here from `screen_text.c`,
  which now uses it.
- `core/hal` holds `jim/hal.h` (`jim_hal_present`, `jim_hal_log`) and
  `jim/input.h` (the OP-1's keys and encoders by name; the pin map is M3.4).
- `core/ui` holds the UI kit's start: the record of what was drawn, the
  encoder colours, header, encoder bar, status and help overlay.
- `core/os` holds the first shell. The mode keys choose synth, drum,
  multitrack or master; the encoders move four values per mode; holding help
  shows the help overlay.
- `platform/sim` holds `jimos-sim`: headless, a virtual clock at 30 frames a
  second, session scripts (`press`, `turn`, `wait`, `screenshot`, `ui`,
  `expect ui|screen|log`), and exact PNGs.
- `./jimos` (`tools/jimos.py`) adds `test`, `ui`, `screenshot` and `sim`.
- `platform/op1/src/hal_op1.c` and the `jimos-os` image hold the same core
  on the device. It presents by copying the canvas into the panel's rotated
  frame and logs to a buffer in SDRAM. The core's state is in SDRAM
  (`.sdram_bss`, zeroed by crt0): 5.8 KB, none of it in L1.

**Results.**

- In the simulator, `tests/ui/shell.jss` passes: 14 expectations and three
  golden screens, all looked at. A run takes milliseconds, and the same
  pixels come out every time. Errors name the line, what was expected and
  what was found; an unknown key lists the valid ones.
- `test_ui` (drawing, formatting, control names, the record) passes on the
  host and in the Blackfin simulator.
- In op1emu, `jimos-os` booted through the stock TE-BOOT from the NAND boot
  area (`OP1EMU_CODEC_READ=97 scripts/emu-e6.sh --boot-rom`, the Samsung
  path) and drew the shell. The screenshot of the whole 334 x 240 video frame
  shows the simulator's start screen, wrapped as E35's window predicts.

`jimos-os` has not been gated or run on the unit. It has no keys yet (M3.4),
so on the unit it would only show its first screen.

## E37: The log over USB (2026-11-30, M3.1)

**Built.**

- **On the device** (`jimos-os`, `platform/op1/src/hal_op1.c` and
  `log_ring.c`): `jim_hal_log` writes lines in the simulator's format
  (`[   s.mmm] level module: text`) into a 16 KB ring in SDRAM.
  - The ring is kept over a restart without power loss when its magic and
    position make sense, and each start adds a `--- boot N ---` line.
  - Vendor request 3 reads it from a position: `value | index << 16`. The
    reply is the position its data starts at (4 bytes), then up to 60 bytes.
    A later start means bytes were overwritten. An earlier one means the
    device restarted with a new log.
  - USB vendor handlers now get the setup packet's index too.
- **On the computer:** `./jimos log [--target device|emu] [--once] [--json]`.
  The device is reached through libusb (`tools/op1_usb.py`), op1emu through
  USB/IP (`tools/usbip_read.py`). `--once` reads what is there and exits;
  `--json` gives one object per line (`t`, `level`, `module`, `text`).
- `scripts/emu-e6.sh` takes `EMU_HOLD_MS` to keep the emulator up for a USB/IP
  client.

**Results.**

- In op1emu (`EMU_HOLD_MS=40000 OP1EMU_CODEC_READ=97 scripts/emu-e6.sh
  --boot-rom jimos-os.ldr`), `./jimos log --target emu --once` read the boot
  line, "JimOS 0.1.0 started" and "usb: started", both as text and as JSON.
- `test_log_ring` passes on the host and in the Blackfin simulator. It covers
  reads, the reply limit, a restart keeping the log, a host ahead of a new
  log, and 20 KB through the 16 KB ring.

Not yet on the unit. Whether the ring survives the watchdog restart on
hardware depends on TE-BOOT's INIT not touching that SDRAM; the boot counter
will tell.

## E38: Which pin is each key? (2026-11-30, M3.4)

**Why.** Key events need the map from expander pins to the OP-1's keys and
encoders.

**Access.** SAFETY.md S4 now lets the guarded driver read a listed set of
expander registers (`platform/op1/twi_reads.def`; the owner's approval,
2026-11-30).

**What the panel script already does.** Every panel script plays TE-BOOT's
whole expander configuration as part of its I²C traffic (`panel_sequence.def`):

- pull-ups, directions and interrupt-on-change on 0x22–0x26;
- 0x26 port B bit 7 driven low;
- 0x27's outputs.

So every JimOS image since the first panel run has left the expanders as
TE-BOOT leaves them, and the key scan needs no write. (An earlier version
replayed part of that set-up again after the panel. The emulator gate
refused it, because S8's compare sees every I²C write as panel traffic.)

**The image.** `jimos-os` (`PINMAP.OP1`, sha256 `f465a370…`, gated and
released) reads GPIOA/B (two bytes at register 0x12) of 0x20 and 0x22–0x26
every 10 ms. It logs the first values, then every pin that changes, for
example `keys: 0x23 A2 0`. Read it with `./jimos log`.

**A map to test.** op1emu's `gui/ui.json` (MIT) models a map, read as
expander 0x20 + bank:

- encoders: quadrature on 0x22 bits 4–11, presses on 0x22 B4–B7;
- mode keys: 0x23 A0–A7 (help, tempo, synth, drum, tape, mixer, t1, t2);
- 0x23 B0–B4: t3, t4, lift, drop, split;
- transport and shift: 0x25 A1–A6;
- the 24 keyboard keys across 0x23–0x26;
- eight keys s1–s8;
- mic and "usb" (COM?) on 0x25 B3 and B4;
- no pin for the volume knob.

**Result in op1emu.** `tap synth`, `tap t1` and `tap enc1` logged 0x23 A2,
0x23 A6 and 0x22 B4, as that map says. op1emu also pulses 0x22 A0 on every
change. The gate passed on every variant (Samsung 157 steps, the same as
TE-BOOT's).

**On the unit.** Install `PINMAP.OP1`. With USB in, `./jimos log` streams
the pins while the owner presses each key in a given order, then turns each
encoder.

**Result (device, 2026-11-30).**

- The log streamed from the unit over USB, the first time `jimos log` ran on
  hardware. The ring started at "boot 1": the install and power cycle lost
  power, so nothing was kept.
- The owner pressed all 57 keys and turned and pressed all four encoders.
  Every pin was where op1emu's map puts it, and every key was clean and
  active low. The map is in [docs/hardware/keys.md](../hardware/keys.md).
- The key expanders' interrupt lines arrive on 0x22: 0x23 on A0, 0x24 on A1,
  0x26 on A2, 0x25 on A3.
- The volume knob moved no expander pin. op1emu reads it from an I²C device
  at 0x54.
- 0x20 A6 and B6 toggle on their own; A7 and B7 pulse with key interrupts.
- The session log is kept locally: `local/hardware-runs/e38-pinmap-20261130.log`.

## E39: The keys drive the shell; the safe area (2026-11-30, M3.4)

**Names.** The keys now use op1emu's names, as the owner asked: help,
tempo, synth … t1–t4, lift, drop, split, s1–s8, seq, rec, play, stop, left,
right, shift, mic, usb, enc1–enc4, and f3 … e5. The same word works in
`jim/input.h`, the simulator's scripts, the log, and op1emu's `tap`.

**The driver** (`platform/op1/src/keys.c`, `keys_decode.c`).

- Every 5 ms it reads 0x22 (the encoders and the interrupt lines). It reads
  a key expander when that expander's line is low, and all of them every
  100 ms.
- Its events go into `jim_os_input`, so the unit's keys drive the same shell
  the simulator tests.
- The map and the quadrature decoding are plain C, tested on both targets
  (`test_keys_decode`): every key on exactly one pin, detents at 00 and 11,
  and a skipped state counted in the last direction.
- It makes no I²C writes.
- Polled I²C costs about 12% of the CPU, which is fine before audio. M3.7
  moves it to interrupts.

**The safe area.** Running `PINMAP.OP1`, the owner saw that the bottom of
the screen is under the bezel, like the right column (E35): about 15 rows,
by eye.

- `jim_os_start` now takes the safe area from the platform. On the Samsung
  panel that is 320 x 145 minus the right column, as a provisional figure
  until it is measured to the pixel.
- The UI kit lays out its header, status line and help inside it; drawing
  may still use the whole canvas.
- The simulator defaults to the same safe area (`--safe` sets another).
  `ui` reports each widget's `visible`; `expect visible` fails a test when a
  widget runs into the hidden area; `screenshot PATH bezel` and
  `./jimos screenshot --bezel` hatch what the bezel hides.

**Results.**

- The simulator session passes with `expect visible`.
- In op1emu, `tap drum`, `tap enc2` and holding help logged "mode drum", the
  encoder press and the help overlay, all drawn inside the safe area.
- `SHELL.OP1` (`b22e7df0…`) gated on every variant and released.

Pending: the shell on the unit, driven by its keys and encoders.

**Result (device, 2026-11-30, the owner's video and the log).**

- The keys and encoders drive the shell. The log shows every press,
  release and turn, and the screen follows: modes, values, the help page.
- The safe area looks right. The owner asked for about 5 more columns on
  the right (E40).
- **Bug:** at many redraws the whole picture came back shifted, wrapping
  sideways or up and down, and stayed shifted until the next redraw (E40).

## E40: The picture shifts at each redraw (2026-11-30)

**Seen.** The owner's video of `SHELL.OP1` on the unit: after a key press or
an encoder turn the whole picture comes back offset. The header's halves are
swapped ("MASTER JIMOS"), and the bars sit at the top or bottom. The offset
stays until the next redraw.

**Why (hypothesis).** On the Samsung panel the frame streams from SDRAM
continuously (PPI, DMA0 in a loop; E26). A wrapped, lasting offset is the
PPI losing its place against the line and frame syncs, as an underrun
would make it. `jim_hal_present` copied the canvas row by row, and a screen
row crosses every stored line of the rotated frame, so each write jumped
512 bytes. That scattered SDRAM traffic during the copy could starve the
video DMA. The older test screens wrote along the stored lines
(`jim_op1_fill`: x outer, y inner) and never showed this.

**Change.**

- `jim_hal_present` copies in the frame's own order, sequential in SDRAM.
- After each redraw the log says when `PPI_STATUS` and `DMA0_IRQ_STATUS`
  change (`jim_op1_display_status`). It only reads them and clears nothing,
  so the display writes stay TE-BOOT's.
- The safe area's right edge moves in to x 314, as the owner asked; M3.17
  measures the bezel to the pixel.
- `SHELL2.OP1` (`495f3cc8…`) gated on every variant and released.

**To check on the unit.** Turn the encoders quickly for a while. If the
picture holds, the hypothesis stands. If it still shifts, the status lines in
the log say whether the PPI reported an underrun or a frame-track error. Then
the next steps are DMA priority over the core in the SDRAM controller, or
drawing into a second frame and switching between them.

**Result with `SHELL2.OP1` (device, 2026-11-30, the owner's second video
and the log).** Still shifting, less than before. The log confirms the
cause:

- `PPI_STATUS` read 0x0800 at boot. That is FT_ERR, the frame-track flag,
  already set before any redraw, so it's a baseline, not this bug.
- At the first redraw it became 0x2800: UNDR, a PPI underrun. It is sticky
  and never cleared here, so it doesn't say how many underruns followed.
- `DMA0_IRQ_STATUS` showed no error, only running and done.

The writes were sequential now, but the copy read the canvas, which is also
in SDRAM, column by column. The core's scattered SDRAM traffic still won
over the video DMA. TE-BOOT never writes `EBIU_AMGCTL` (its core/DMA
priority bit stays at reset: core first, per op1emu's register traces), so
changing that priority would have no provenance.

**Change: the copy by memory DMA**
(`jim_op1_display_copy`, `op1_display.c`).

- Memory DMA stream 0 (channels 12/13, 0xFFC00F00/0xFFC00F40, as op1emu
  models them) does the rotation. Among DMA channels the PPI's DMA0 has the
  higher priority, so the copy cannot starve the video. op1emu's notes say
  the stock firmware also feeds its display by memory DMA.
- A DMA modify step is a signed 16-bit value, so the copy goes in bands of
  32 rows (the source steps back 31 rows), and in two blocks per band at
  the frame's wrap: 10 transfers for the Samsung screen.
- The core waits without touching SDRAM. If a transfer fails, the core
  copies and the log says so.
- These registers are not among the frame-streaming values S8's compare
  holds to TE-BOOT's.

**Result (op1emu).** After taps the frame is drawn correctly, wrap
included, and no copy failed. op1emu doesn't model SDRAM contention, so
whether the shifting is gone is for the unit to show. `SHELL3.OP1` gated on
every variant and released.

**Result with `SHELL3.OP1` (device, 2026-11-30).** It still shifts. The log
shows the first few redraws clean, then UNDR again at 2.4 s. The memory DMA
copy helped, but the core still drew the whole 100 KB canvas in SDRAM at
every redraw, uncached and with the core first in the SDRAM controller's
arbitration.

## E41: Drawing in L1 tiles (2026-11-30)

**Evidence.** op1-sdk's measurements of the stock firmware on a unit
(`local/sources/landscape-op1-sdk/features/meminfo/README.md`): it runs with
data CPLBs over all of SDRAM, so with the data cache on, and its screen
buffers are write-through. Its core does not make uncached SDRAM accesses
the way the canvas did.

**Change** (the design system-budget.md chose: draw in L1 tiles, move them
by DMA).

- **Canvases have an origin** (`jim_canvas.x0, y0`). Drawing takes screen
  coordinates and is clipped to the canvas, so a scene can be drawn whole or
  tile by tile.
- **The platform asks for drawing.** `jim_hal_present(void)` asks the
  platform to draw the scene with `jim_os_draw(&canvas)`. The simulator does
  it in one pass. The unit draws 32 x 32 tiles into a buffer in L1 data, and
  memory DMA moves each into the frame (`jim_op1_display_copy`, now per
  block).
- The core touches no SDRAM to draw. The 100 KB canvas in SDRAM is gone.
- `test_os_tiles`, on the host and in the Blackfin simulator: the scene drawn
  in 32 x 32, 40 x 40, 7 x 13 and 32 x 5 tiles equals the scene drawn whole,
  pixel for pixel, at start, after inputs and with the help overlay. The
  simulator's goldens are unchanged.

**Result (op1emu).** The help overlay and the modes draw correctly, wrap
included. `SHELL4.OP1` gated on every variant and released.

**Result (device, 2026-11-30).** "Works great!" (the owner).

- The picture holds through hard encoder spinning and key mashing.
- In the log, 228 inputs and about 247 redraws passed without `PPI_STATUS`
  ever showing UNDR: it stayed 0x0800, the frame-track flag set since boot.
- The shift is fixed.
- The lesson: on this unit the core must not stream through uncached SDRAM
  while the panel's video runs. Draw in L1, move with DMA, and leave SDRAM
  to DMA, or to the cache once it's on.

Logs: `local/hardware-runs/e39-e41-shell-20261130.log`.

## E42: The safe-area finder (2026-11-30, M3.17)

**Why.** The safe area (E39, E40) is the owner's estimate. The owner asked for
a tool to set it to the pixel on the unit.

**Built** (`core/os/src/safe_finder.c`).

- shift + help opens a page with four one-pixel lines over a faint 10-pixel
  grid, one per encoder in its colour: enc1 (blue) the left edge, enc2
  (green) the top, enc3 (white) the right, enc4 (orange) the bottom.
- Each detent moves its line one pixel, clockwise right or down. A line
  stops at the screen's edge and never crosses its opposite.
- The values show in the middle, and each change is logged, for example
  `safe: left 0 top 0 right 313 bottom 144 rect 0,0,314,145`.
- help closes the page, and its rectangle becomes the safe area until the
  next restart.
- The finder is part of the core, so the simulator tests it
  (`tests/ui/safe_finder.jss`: opening, moving, clamping, closing, the shell
  laid out in the new area, two goldens).

**On the unit.** `SHELL5.OP1` (`82def697…`) gated on every variant and
released. The owner moves each line to the last pixel visible and reads out
the logged rect.

**Result (device, 2026-11-30, the owner's eye and the log).**

- The owner set each line to the last pixel visible. Final values: left 0,
  top 0, right 316, bottom 146. On the test unit's Samsung panel the visible
  screen is columns 0–316 and rows 0–146. The bezel hides columns 317–319
  and rows 147–159 (13 rows), which agrees with E35 (column 319 and row 159
  hidden).
- The safe area is now 0,0,317,147 in `jimos-os` and the simulator's
  default. Goldens were regenerated and looked at.
- The log line no longer repeats "safe:".
- `SHELL6.OP1` gated on every variant and released.
- Log: `local/hardware-runs/e42-finder-20261130.log`.

## E43: The codec's clock, outputs off (2026-11-30, M3.6)

**Question.** Which master clock does the OP-1 feed its codec? The sample
rate depends on it (docs/hardware/audio-codec.md).

**Pins (SAFETY.md S8, the owner's approval).** TE-BOOT makes no sound, so it
never hands SPORT0's pins to the codec. On the Samsung path, after the panel
script, `jim_op1_panel_audio_pins` now sets port G as the stock firmware
leaves it on the test unit (E23): `PORTG_MUX` 0x0550, `PORTG_FER` 0x8FFC.
The gate accepts exactly those final values, only on that path.

**The measurement** (`platform/op1/src/codec.c`). It writes nothing unless
the codec answers its board-check read. Then it writes the allowlist's
data-sheet set-up, outputs off:

- R15 reset;
- R6 0x17: the DAC on; the outputs, ADC, microphone and line in off;
- R4 0x12;
- R5 0x08: the DAC muted;
- R7 0x4A: master, 24-bit I²S;
- R8 0x20: normal mode at 256 fs, so the frame rate is the master clock
  divided by 256;
- then 200 ms for VMID, and R9 active.

SPORT0 receives by DMA (channel 3, a 256-word autobuffer in L1). The
measurement counts the words received in one second of the core's cycle
counter. The headphone volume is never written, and the outputs stay powered
down: no sound.

Expected frame rates, by master clock:

| Master clock | Frame rate |
|---|---|
| 11.2896 MHz | 44,100 |
| 12 MHz | 46,875 |
| 12.288 MHz | 48,000 |
| 16.9344 MHz | 66,150 |

**On the way.**

- The first version polled SPORT0's FIFO. op1emu delivers SPORT data only
  by DMA, so DMA it is, which is also how audio will run.
- Bit 9 of RCR2 is RXSE (the secondary channel), not the stereo frame sync,
  which is bit 8. op1emu's register model showed it.
- **A bug in the emulator tool, not the image.** With `emu-e6.sh --boot-rom`
  the image hung the emulated boot ROM at about 4 ms when its boot stream
  ended just past the seventh 256-byte chunk of its last NAND page. The same
  image installed by TE-BOOT's own installer (the gate) booted fine.
  `tools/emu_nand_boot.py` now writes one ECC-valid blank page after the
  stream: an erased page's OOB is not the ECC of its all-0xFF data, and the
  ROM reads past the stream's end. The boot-ROM path boots again.

**Result (op1emu).** 88,200 words in 1,000 ms: 44,100 frames a second, the
emulator's fixed rate, with no overflows. This proves the mechanics, not the
board. `CLOCK.OP1` gated on every variant and released. It runs the
measurement at start-up and logs it, then runs the shell. Pending the unit.

**Result with `CLOCK.OP1` (device, 2026-11-30).**

- The codec answered and took every write.
- SPORT0 received nothing: 0 words, `RCR1` 0x4401, `RCR2` 0x011F, `STAT`
  0x0040 (only the idle transmit-hold flag).
- No bit clock or frame sync reached the receive side. The likeliest reason
  is that receive is framed by the ADC's clock (RECLRC), which the outputs-off
  set-up powers down with the ADC.
- A second doubt: which RCR2/TCR2 bit is the stereo frame sync. op1emu models
  bit 8; ADI's headers (from memory) put it at bit 9, with bit 8 the
  secondary channel. The hardware reference wasn't available.

**Change (`CLOCK2.OP1`).**

- Both directions are measured at once. Transmit sends zeros by DMA (channel
  4) to the muted DAC, with the outputs still powered down, and is framed by
  the DAC's clock (PBLRC).
- Bits 8 and 9 are set on both sides: whichever is the stereo bit, words
  count. The secondary channel can only double the count, and the doubled
  candidates (88,200, 93,750, 96,000, 132,300 frames a second) don't collide
  with the single ones.
- In op1emu: 176,400 words received and 176,400 transmitted. That's 44,100
  frames, doubled by the secondary channel as predicted.
- `CLOCK2.OP1` gated on every variant and released.
- The first log: `local/hardware-runs/e43-clock1-20261130.log`.

**Result with `CLOCK2.OP1` (device, 2026-11-30).** Neither direction moved:

- 0 words received, 0 transmitted.
- `STAT` 0x0008: TXF, the transmit FIFO full. The DMA filled it, and no bit
  clock shifted anything out.
- So no clock reaches SPORT0 at all. The suspects:
  - the pins: SPORT0 on other pins, or the stock firmware's `PORTH_MUX`
    0x000C, against TE-BOOT's 0x00CC that JimOS keeps;
  - the codec's master clock: from somewhere the stock firmware enables;
  - settings that didn't take.
- E23's snapshot has no SPORT registers. It does show two more stock
  settings: `EBIU_AMGCTL` 0x01F2, with CDPRIO set, so DMA has priority over
  the core for SDRAM (E40's question), and the data cache on (`DMEM_CONTROL`
  0x101B).

**Next: read the stock firmware's audio set-up on the unit.** `jimos.regs`
0.3.0 (local, not in this repository; built with the Opus kit and JimOS's
toolchain) adds SPORT0/1 configuration and status (never their data
registers), DMA channels 1–7, `SIC_IAR4`–`SIC_IAR7` and the DMA traffic
control registers. It reads only, as in E23.

Logs: `local/hardware-runs/e43-clock1-20261130.log`, `e43-clock2-20261130.log`.

## E44: The stock application's audio set-up, read statically (2026-11-30)

**Why.** On the unit no clock reached SPORT0 in either direction (E43). The
owner asked whether Opus was really needed to see what the stock firmware
does. It wasn't: the teardown's disassembly of the stock application
(`local/firmware-analysis/disasm_vdk_*.txt`) answers it directly. These are
notes from reading it, not copied code (ADR 0005).

**The audio set-up** (around 0x191AB40, called from the start-up sequence at
0x19F05EA):

- **Pins.** `PORTG_MUX` = (old & 0xFC00) | 0x150 and `PORTG_FER` |= 0x87C0,
  giving E23's 0x0550 and 0x8FFC, plus `PORTG_HYST` bit 8.
- **SPORT0.** `RCR1` and `TCR1` 0x4400 (clock falling edge, frame sync
  required); `RCR2` and `TCR2` 0x021F. The stereo frame sync is bit 9 and
  the words are 32-bit. op1emu models the stereo bit at bit 8, wrongly.
- **A branch on a flag** (`0xFF906A54`, set through a pointer): either the
  embedded codec at 0x1A, or three routines writing a chip at **0x4A**
  (registers 0x02–0x17). That chip is not on our bus map, and its register
  pattern resembles a Cirrus Logic CS42L5x codec (not identified). Likely
  board revisions: our unit's embedded codec answers (E29).
- **The embedded codec's sequence.**
  1. R15 reset; R6 0x10 (everything on but the outputs); R9 0.
  2. R0–R5 from a table.
  3. **R7 0x4E:** master, 32-bit, I²S.
  4. **R8 0x22:** normal mode, 384 fs, so the master clock is **16.9344
     MHz**.
  5. 100 ms, R6 0x00 (outputs on), 100 ms, then R9 active.
- **Before it** (0x19A4588, two start-up steps earlier): a helper (0x19AF064)
  sets bit 5 of a shadow byte and writes it to expander **0x27 register
  0x0A**, waits 1 ms, and writes it again with bit 5 set. 0x27 is an
  **MCP23008**: TE-BOOT gives it `IODIR` 0xDF (GP5 the only output) and
  `OLAT` 0x00. So the stock application raises GP5 at every start and
  TE-BOOT never does. It is likely the codec's reset, its oscillator enable
  or audio power: without it the codec answers I²C but makes no clock, as
  E43 saw.
- **Other stock settings seen:**
  - `VR_CTL` 0x70B0 (CLKBUF output on), where our boot path leaves it 0;
  - `EBIU_AMGCTL` 0x01F2 (DMA has SDRAM priority);
  - the data cache on.

  Not needed for this step.

**Change (`CLOCK3.OP1`).**

- An S4 allowlist entry, `0x27 0x0A 0x20`, with this static reading as its
  provenance (the owner's approval, its own commit). Also R7 0x4E under the
  codec's data-sheet exception.
- The measurement now drives GP5 high and waits 50 ms. Then it uses the
  stock values: R7 0x4E, R8 0x22, `RCR2`/`TCR2` 0x021F. The outputs stay off
  and the DAC muted.
- In op1emu: 88,200 words a second each way. That reads as 44,100 frames
  and a 16.934 MHz master clock (op1emu's rate is fixed, so this proves the
  mechanics only). `CLOCK3.OP1` gated on every variant and released.

## E45: Run an image from RAM over USB (2026-11-30, M3.3)

**Why.** Each hardware experiment needed the owner's hands: COM, TE-BOOT,
upload, eject, install, power cycle. The owner asked for a hot-swappable
loop. SAFETY.md S5's developer commands (the owner's approval, 2026-11-30)
allow it: the installed image receives an image into RAM and runs it, and
nothing is written to NAND, OTP or I²C.

**Built.**

- **USB.** Host-to-device vendor requests with data on endpoint 0
  (`jim_op1_usb_on_vendor_out`). On the unit the data comes as its own
  packet. op1emu's model puts it in the same FIFO load as the setup packet,
  and the driver accepts both.
- **The protocol** (`op1_ramrun.h`):
  - request 4 sends a chunk (value | index << 16 is the offset) into a 1 MB
    staging area at 0x02800000;
  - request 5 (value 0x7E57, data: length and CRC-32) checks the length,
    the CRC and the first LDR header, then starts the run after the status
    stage.
- **The loader** (`ramrun.c`, section `.ramrun_text` at 0x02C00000 in SDRAM:
  it replaces L1, so it can't live there and calls nothing outside itself).
  It runs these steps in order:
  1. Arms the watchdog for 8 s.
  2. Disconnects USB and stops SPORT0, its DMA and memory DMA. The panel's
     video DMA keeps running.
  3. Loads the LDR's blocks as the boot ROM would: memory DMA into L1
     instruction memory, core copies and fills elsewhere.
  4. Writes the hand-off record and jumps.
- **What outlives a run** (`.persist` at 0x02400000, never loaded or zeroed,
  in a fixed order): the hand-off record, the frame buffer, the video's DMA
  descriptor (moved from L1 `.bss`) and the log ring. One log covers the
  base and every run.
- **Hand-off.** The record carries the 64-bit cycle count at the jump. A
  watchdog restart zeroes the counter, so a stale record reads as from the
  future and is ignored. A loaded image skips the clocks and the panel's
  power-up and feeds the watchdog every loop. If it hangs or faults, the
  watchdog restarts the unit into the installed image; COM isn't held, so
  TE-BOOT isn't involved.
- **`./jimos run IMAGE.ldr [--target device|emu]`.** It packages the image,
  requires a passing gate record for its exact bytes (running the gate if
  needed, S5), then sends it in 56-byte chunks (op1emu's EP0 FIFO holds 64
  with the setup packet) and starts it.
- **`tools/mkldr.py` emits no FILL block for a segment with no file bytes.**
  `.persist` and `.sdram_bss` had been zeroed by the boot ROM and the loader
  at every load; crt0 zeroes `.sdram_bss` anyway. This changes every image's
  bytes (fewer blocks); all were rebuilt.

**Results (op1emu).**

- The base boots through TE-BOOT, takes 39 KB in well under a second, and
  jumps.
- The loaded image skips the panel's power-up, logs `ramrun: running from
  RAM, load 1`, reconnects USB and serves its log. A second run from the
  loaded image works too (load 2).
- One log stream: boot 1 (the base), boot 2 (load 1), boot 3 (load 2).
- The watchdog's recovery can't be tested there (op1emu doesn't model the
  watchdog); the unit will show it.
- `BASE.OP1` (`96119f2f…`) gated on every variant and released. It also runs
  E44's measurement at start-up.

**On the unit.** One install of `BASE.OP1`, then experiments by
`./jimos run`, unattended.

**Result (device, 2026-11-30).** The owner installed `BASE.OP1` once.

- **A run:** `./jimos run` sent 39 KB in 0.2 s, and the loaded image
  reconnected and logged `running from RAM, load 1`. The screen held across
  the jump (the owner).
- **The watchdog:** `jimos-os-hangtest`, run from RAM, logged its warning
  and hung. The watchdog restarted the unit into the installed base, back on
  USB about 6 s later (boot 5).
- **A bug the log showed:** the first RAM image had itself been restarted
  after 8 s, an unplanned boot 3. `jim_op1_ramrun_feed` wrote `WDOG_STAT`
  with a 16-bit store, and `WDOG_STAT` is a 32-bit register: the store is
  ignored. Now 32-bit. The feed runs in the loaded image, not the base, so
  no reinstall was needed. A RAM image with the fix ran past 30 s without a
  restart.

## E46: Is the stock application's other codec, at 0x4A, on this board? (2026-11-30, prepared)

**Why.** No audio clock ever reached SPORT0 from the embedded codec (E43,
E44). The stock application branches between the embedded codec at 0x1A
and a chip at 0x4A. The flag that chooses is set in its encrypted L1 code
and data (CALLBACK|INDIRECT boot blocks), which static reading can't see.

**The probe (the owner's approval, S4's read list).** At start-up `jimos-os`
reads register 0x01 (one byte) of 0x4A and logs the answer or the I²C
status. In op1emu it "answers" 0x00, because the emulator acknowledges every
address and returns 0 for unmodelled chips. Only the unit can say.

**What the stock application does on the 0x4A branch** (static reading,
literal values only; `??` marks values computed at run time):

1. Through its expander helper (0x19AE914), it sets **bit 4 of expander
   0x20's port B latch** (register 0x15), then waits 1 ms. TE-BOOT only ever
   writes 0x00, 0x08, 0x20 and 0x28 there, so bit 4 is never set; the panel
   uses bits 3 and 5.
2. It reads one byte from 0x4A, then writes 0x05 = 0x20 and 0x06 = 0xA5.
3. It writes 0x02 = ??, 0x08 = 0x09 = 0, 0x12 = 0x13 = 0, 0x16 = 0x17 = 0,
   0x0D = 0x80, 0x04 = ??.
4. It writes 0x0F, 0x0E, 0x03 and 0x07 = ??, then 0x08 = 0x90, 0x0C = 0,
   0x10 = 0x40, followed by volume steps on 0x08, 0x09, 0x16 and 0x17.

**So a "no answer" from 0x4A is not proof that it's absent:** bit 4 of
0x20's port B may hold it in reset or unpowered. If the probe on the unit
doesn't answer, the next step is to raise that bit. That is a write to the
panel's own expander (0x20 0x15 0x38: bit 4 with the panel's bits 3 and 5),
which needs the owner's approval under S4 (the allowlist) and S8 (0x20 is a
panel device in the gate's compare).

**The image.** `BASE2.OP1` (`bd9b074b…`) has the probe, the screen blanker
(E47) and the 32-bit watchdog feed. It is gated and released, for the next
session's install.

## E47: The screen blanker (2026-11-30)

The panel is an OLED, and a still picture held for hours burns in (the
owner's worry). The core now blanks the screen after 30 s without input:
black, but for one dim 2x2 dot inside the safe area that moves every 2 s
(a redraw every 2 s, nothing else). The first input only wakes the screen.
It's logged ("screen asleep", "screen awake") and recorded (`sleep`).
`tests/ui/sleep.jss` covers it, with a golden; in op1emu the screen fell
asleep at 30 s. Every image built from now on blanks itself.

## E48: The core plays an instrument (2026-11-30, simulator first)

**Built.**

- `jim_os_set_engine` takes the platform's instrument and its state memory.
  The core doesn't include engines (the layer rules), so modules will plug
  in the same way.
- **The keyboard plays it in every mode:** f3 is MIDI 53. Left and right
  shift the octave from −2 to +2, and each held key remembers its note, so
  an octave change mid-press still releases the right one.
- **The encoders set its four parameters in synth mode,** and the core sends
  the starting values once so the engine matches the screen.
- **The platform pulls audio** with `jim_os_audio` (up to 512 frames a
  call). Input reaches it through a lock-free single-producer,
  single-consumer queue, ready for an audio interrupt.
- **The simulator** renders on its virtual clock (44.1 frames a
  millisecond, exactly), writes the session to a WAV file with `--wav`, and
  checks it with `expect audio active` and `expect audio silent` (the peak
  over the last 100 ms against −60 dBFS).

**Result.**

- `tests/ui/sound.jss` passes: silence, a held c4 sounding, silence after
  the release, and an octave up.
- `audio_stats.py` on its WAV: peaks around −19 dBFS, no clipping, the
  release dying out over about 2 s.

**On the device side (op1emu).**

- `platform/op1/src/audio_op1.c` drives SPORT0 transmit with the stock
  application's settings (`TCR1` 0x4400, `TCR2` 0x021F). DMA channel 1 is
  mapped to SPORT0 transmit, as in the stock (peripheral map 0x4000).
- It plays an autobuffer ring in L1 data bank B: two halves of 128 stereo
  frames. The main loop renders the half the DMA isn't playing, with
  `jim_os_audio`.
- `jimos-os` plays the sub engine, its state also in bank B. Bank B now
  holds 12.5 of 16 KB.
- An op1emu patch (0014) writes the SPORTs' output to a WAV file
  (`OP1EMU_AUDIO_WAV`). `scripts/bootstrap-emulator.sh` now also removes
  untracked files before applying the patches; a patch that adds files
  failed on a second run otherwise.
- **Result:** `tap c4`, `tap e4` and `tap g4` in op1emu came out of SPORT0
  as three notes. Peaks around −19 dBFS, as in the simulator; no clipping;
  the same release.
- On the unit this is silent until the codec makes a clock (E43–E46).

**For the next session.** `BASE3.OP1` (`6674703f…`) replaces `BASE2.OP1`.
It has the 0x4A probe, the screen blanker, the 32-bit watchdog feed and the
audio path, and is gated on every variant. Install it once; the rest goes by
`./jimos run`.

**Result (device, 2026-12-01).** With `BASE3.OP1` installed, the probe of
0x4A gets no answer (status 2, a NACK). On this board that's taken as
absence: TE's start-up on Samsung boards makes expander 0x20's port B bit 4
an input (`IODIRB` 0xD0), so it can't be the 0x4A chip's power or reset
here. The stock application's 0x4A branch, which drives that bit, is for
the other board type. The request to write it is withdrawn.

## E49: The core clock, and whether codec writes take (2026-12-01)

- **The CPU clock.** Counted against the host's USB frames (1 ms each,
  exactly): CCLK = 400,026,823 Hz over 1,000 frames, so CLKIN is 25.0 MHz.
  `VR_CTL` reads 0x70B0, the stock's value, so the CLKBUF output was already
  on. (The `VR_CTL` = 0 write seen earlier happens only in op1emu's boot
  ROM.) CLKBUF passes 25 MHz, so it can't be the codec's 16.9344 MHz.
- **Codec writes take.** R0 (left line in, muted) read 0x9700, then 0x9600
  after writing 0x096, then 0x9700 after restoring 0x097 (data-sheet
  entries, own commit). The codec's control side works: master mode, the
  rate and "active" are all set.

## E50: The SPORT as clock master, the codec as slave: a tone? (2026-12-01)

**Test.**

- The codec as slave (R7 0x0E, data-sheet entry), outputs off and muted
  while set up.
- SPORT0 drives the bit clock and frame sync: 80 MHz / 28 = 2.857 MHz,
  32 clocks a channel, about 44.6 kHz.
- Then headphones at −24 dB, the DAC unmuted, the outputs on, and C4 held
  from the sub engine.
- The image (`jimos-os-slavetest`) needed more than 32 KB of L1 code.
  `op1.ld` now uses all 48 KB of L1 instruction SRAM (32 + 16, contiguous;
  the stock image uses 48), gated.

**Result (the owner, listening).** Nothing. Every codec write succeeded.

**What it means.** The codec makes no clock as master (E43–E44) and no sound
as slave. In both cases its DAC needs the master clock (16.9344 MHz, R8
0x22), and the master clock is the missing piece. Ruled out so far:

- CLKBUF (25 MHz, and already on);
- the CPU timers (the stock uses none but the display's);
- expanders 0x26 (its only output stays low in the stock too) and 0x27 (GP5
  already raised);
- 0x20's port B bit 4 (an input on this board).

**Left.** The power manager (0x09, an LTC3576 with three switching
regulators). TE-BOOT writes only its register 2 (0x00, then 0x03) for the
panel. The stock application writes it 13 times, with values computed at
run time. An audio supply rail that only the stock application switches on
would leave the codec's control interface answering and its oscillator dead.
That is a hypothesis, unconfirmed. The power manager sets regulator
voltages: no write without hard evidence and the owner's approval (S4).

## E51: The stock application's power-manager writes, read statically (2026-12-01, in progress)

The power manager (0x09, an LTC3576, inferred) driver keeps a shadow byte
per register at 0x01DE4F78–7B, zeroed at start (a FILL block). Each setter
changes some bits and writes the whole byte. The register numbers come from
variables in the stock image's unencrypted SDRAM data:

| Shadow | Register | Setters (callers) |
|---|---|---|
| 0x01DE4F78 | 0 | 0x1A1152C (bit 9 of a 16-bit field); 0x1A119EC |
| 0x01DE4F79 | 1 | 0x1A11410: bit 1 set or cleared by its argument (start-up 0x19F0120, R0 = 1, if a flag is set; and a power state machine at 0x193Cxxx) |
| 0x01DE4F7A | 2 | 0x1A11498: four 2-bit fields, (channel, value < 4); TE-BOOT's 0x00 then 0x03 are this register |
| 0x01DE4F7B | 3 | 0x1A11454: bit 7 |

So the stock application writes **register 1 = 0x02** (bit 1) early in its
start-up; TE-BOOT never writes register 1. Register 2's 2-bit fields look
like per-regulator modes. What these bits do needs the LTC3576 data sheet,
which this machine couldn't fetch (analog.com timed out); the owner is
fetching it. No write to the power manager without it and the owner's
approval.

## E52: A bus tap in the stock firmware: one capture of everything (2026-12-01)

**Why.** Each question about what the stock firmware does to the hardware
has so far cost a round trip: install Opus, read, reinstall JimOS. The owner
asked for one capture that logs everything, kept as a file to search later.

**The tool.** `jimos.bustap` 0.1.0, an Opus 2 plugin kept in
`local/opus-bustap/` (built with the Opus kit and JimOS's toolchain; not in
this repository, like `jimos.regs`). `decode.py` there turns its log into
seconds and device names. What it records, in
`mods/jimtap/tap.txt`:

- **At plugin start:**
  - about 110 configuration registers (clocks, pins, timers, SPORT0/1, DMA
    1–4, interrupts, TWI);
  - the stock drivers' shadows: the power manager (0x01DE4F70), the power
    driver's variables (0x018B62A0), the expanders (0xFF907860), and the
    codec's register 0 as read at start (0x01BA1600).
- **From then on, every call of the stock I²C driver's two entry points.**
  - The driver queues requests and an interrupt serves them.
    `twi_write(dev, n, bytes, cb)` at 0x01A69024 and
    `twi_read(dev, reg, n, cb(data or 0, ctx), ctx)` at 0x01A69238 (read
    from the disassembly).
  - Both entries are `jump` places with way-back stubs (the same 8 bytes at
    each: LINK, push, SP adjust).
  - Writes are logged with their bytes.
  - For reads, the callback is wrapped, so the log holds the bytes each read
    returned. The wrapper then calls the caller's own callback with the
    caller's own context. A result identical to the last from the same
    device and register is counted, not logged.
  - Both hooks call the stock function as ordinary calls with their own
    arguments. A tail call would write into the caller's argument slots
    (checked in the disassembly).
- **Every quarter second,** the registers and shadows again; changes are
  logged.

It never writes a hardware register. Its only write is the log, appended
about once a second, kept within Opus's flash headroom and stopped at 8 MB.

**What it can't see:**
- the order of the writes before plugins load (only their results, through
  the shadows);
- hardware the session doesn't exercise;
- register changes shorter than a quarter second.

**Run (2026-12-01).** One session on the unit (Opus 2 core 2.68) of about
5 minutes, following a checklist:
- idle;
- notes on the speaker;
- the volume knob from minimum to maximum;
- headphones in and out;
- USB out and back in;
- the mic key cycled;
- a recording to tape;
- tilting;
- every encoder.

The capture is `local/captures/bustap-20261201.txt`: 1.07 MB for the
session, then a second start. No events were dropped.

0.1.0's file never reached the USB disk: Opus didn't show it. 0.1.1 raised
the folder's `max` from 16 KB to 16 MB and the whole file appeared. So the
folder's `max` also limits what is copied out, which the kit's docs don't
say. 0.1.1 never truncates and splits an earlier capture into 15 KB parts.
Side effect: the plugin's folder took Opus's last free disk folder, so
`opus.splash` got none while it was installed.

**First findings** (codec bytes as sent: the first byte is the register
times two plus data bit 8):

- **The codec's whole set-up comes after plugins load**, about 3.7 s after
  the plugin started, so the log has it in order:

  | Order | Write | Value |
  |---|---|---|
  | 1 | R15 | reset |
  | 2 | R6 | 0x010 |
  | 3 | R9 | 0 |
  | 4 | R0, R1 | 0x100 |
  | 5 | R2, R3 | 0x080 |
  | 6 | R4 | 0x010 |
  | 7 | R5 | 0 |
  | 8 | R7 | 0x4E |
  | 9 | R8 | 0x22 |
  | 10 (0.1 s later) | R6 | 0x000 |
  | 11 (0.1 s later) | R9 | 1 |
  | 12 | R1 | 0x117 |

  Later:
  - volume changes are writes to R2 and R3 (0x07B at the knob's top end);
  - R4 0x014 and back while the mic was in use.
- **Expander 0x27, just before:** `OLAT` 0x00, then 0x20. After the codec's
  set-up:
  - `IODIR` 0xDF, then 0x5F (GP7 an output, driven low) for about 3.4 s,
    then 0xDF again;
  - around 45 s, `IODIR` stepped through 0xD0, 0xD8, 0xDC and 0xDE
    repeatedly, with `GPIO` reads following. That looks like open-drain
    signalling on GP0–GP3, during the checklist; not yet matched to a step.
- **0x58: a speaker amplifier,** inferred (register 1 written 0x23, then
  0x43, at 7.2 s; its address matches TI's TPA2028D1 class amplifiers).
  JimOS has never written it.
- **The power manager:**
  - after plugins load, only register 2 (0x03, then cycled 0x00/0x03) and
    register 3 (0x00);
  - register 1 isn't written after plugin load (E51's start-up write
    happens before, or wasn't taken).
- **Also on the bus:**
  - 0x53, the accelerometer: set up with 0x2C 0x0A, 0x31 0x04, 0x2D 0x03
    then 0x0B, then read from 0x32 (6 bytes);
  - 0x54, the volume knob: register 0, read about 137 times with changes;
  - 0x64, the LTC2941 battery gauge: control 0xE0, then registers 0–3 every
    8 s, with the count rising while charging.

**Compared with JimOS (E43–E50).**

- **JimOS's codec writes match the stock firmware's where clocking is
  concerned:** the same R7 0x4E, R8 0x22, the oscillator powered, and R9
  active last. The rest are levels and input routing.
- **The registers the tap logged changing** (the first look, 7.25 s, comes
  after the codec's set-up, so these are the state audio runs with):
  - the stock audio pins (`PORTG_FER` 0x8FFC, `PORTG_MUX` 0x0550, as JimOS
    already sets);
  - `PORTG_HYST` 0x0101;
  - SPORT0 `TCR1` and `RCR1` 0x4401, `TCR2` and `RCR2` 0x021F;
  - DMA1 and DMA2 in descriptor mode;
  - `TWI_CLKDIV` 0x0811;
  - **`PORTGIO_DIR` 0x4000 → 0x4002 and `PORTGIO` bit 1 set: PG1 driven
    high.** JimOS has never driven PG1.
- **PG1 in the stock code.** One function, at 0x0193EE7C in the stock
  image's power code: the same source file as `pwr::gauge_init`
  (`bf_utils.cpp`). It is called from the encrypted L1 code. It does two
  things:
  - once, guarded by a flag at 0xFF900464: clears `PORTG_FER` bit 1 (PG1 a
    GPIO), clears PG1 (`PORTGIO_CLEAR`), makes it an output (`PORTGIO_DIR`
    bit 1);
  - every call: sets it high (`PORTGIO_SET`).

  Nothing in the readable code drives PG1 low.
- **Hypothesis:** PG1 enables the audio section's supply or its clock
  oscillator. The codec's control interface answers (its digital supply is
  on) but no clock comes out. That is consistent with E43–E50 and replaces
  E51's power-manager suspect, whose register 1 the stock firmware doesn't
  write after start-up.
- **To test:** drive PG1 high as the stock firmware does (FER bit 1 clear,
  clear, DIR bit 1, set) before the codec's set-up, then measure the clock
  (E43's measurement).
  - That is port G, under S8, so it needs the owner's approval and an S8
    exception like the stock audio pins'.
  - The stock firmware drives it on this same Samsung unit with this panel,
    so it coexists with the panel.
  - The speaker would then also need the amplifier at 0x58 (register 1 0x23,
    then 0x43, from this trace; S4's allowlist). Headphones don't.

## E53: PG1 high before the codec: does the clock start? (2026-12-01)

**Why.** E52: the stock firmware drives PG1 high from its power code, and
JimOS never had. Hypothesis: PG1 enables the audio section's power or its
clock oscillator.

**Change.**
- `jim_op1_panel_audio_power` (panel.c; SAFETY.md S8, the owner's approval,
  2026-12-01): on the Samsung path, after the audio pins, it drives PG1 as
  the stock firmware does: clear, make it an output, set it high.
- `jimos-os` calls it before E43's clock measurement (GP5 high, then 50 ms,
  then the codec as master, then counting SPORT0's words for a second).

**Gate.**
- `RAMRUN.OP1` (package sha256 7bfc023f…) passes the emulator gate. The
  Samsung run ends with `PORTGIO_DIR` 0x4002, which the compare accepts
  only on that path.
- The new final-direction check fails the same run with the exception
  switched off.

**Run** (from RAM over BASE3, 2026-12-01; log
`local/hardware-runs/e53-pg1-20261201.log`).

**Result: no clock.**
- `PG1 high: 0`, so the pin was driven.
- Then, as in E43–E50:
  - status 3: no word received and none transmitted in 1000 ms;
  - SPORT0 `STAT` 0x0008: the transmit FIFO full, never clocked out.

PG1 alone isn't what the codec lacks.

**Left, from E52's capture:**
- The power-manager shadows at plugin start read register 0 = 0xFF and
  register 1 = 0xFE. E51 had expected register 1 = 0x02. Register 2 later
  becomes 0x03. These are values the stock firmware wrote before plugins
  load, never written by TE-BOOT or JimOS. Their meaning needs the LTC3576
  data sheet. No power-manager write without it and the owner's approval
  (S4).
- The rest of the stock firmware's start-up before plugin load is visible
  only statically (the start-up sequence around 0x19F0xxx).
- Minor differences in the codec sequence: R0–R3 levels, and R6 0x010 with
  the ADC on.

## E54: The power manager's regulator enables (2026-12-01)

**Why.** PG1 alone didn't start the codec's clock (E53). The LTC3576 data
sheet (`local/datasheets/adi/LTC3576.pdf`) explains the power manager. It
is write-only, with four registers:
- 0: the voltages of regulators 1 and 2;
- 1: regulator 3's voltage, the I²C enables of regulators 1–3 (bits 1–3,
  each OR'd with its EN pin), and USB on-the-go (bit 0);
- 2: modes and the input current limit;
- 3: charger disable and suspend.

Register 1's power-on value is 0xF0: no I²C enables. TE-BOOT never writes
it.

**Evidence.**
- The stock start-up function 0x01A1152C fills the copies with 0xFF, 0xFC,
  0x03 and 0x00, and drives PH9 low as TE-BOOT does.
- The setter 0x01A11410 sets or clears bit 1 and writes the whole byte to
  the register named by 0x018B62CC.
- On the test unit (E52) that variable was 1, and the copy read 0xFE at
  plugin start. Register 2's copy followed its bus writes exactly, so the
  copies reflect what was sent.

So the stock firmware runs with register 1 = 0xFE: all three regulators
enabled over I²C. Under TE-BOOT and JimOS, only those whose EN pins are
tied on run.

**Change** (the owner's approval, 2026-12-01; SAFETY.md S4's second static
entry, S8's exception). After PG1 and before the codec, `jimos-os` writes
0x09 register 1 = 0xFE, then waits 100 ms. The gate passes. With the
exception removed, the compare fails the Samsung run.

**Result** (from RAM over BASE3, 2026-12-01; log
`local/hardware-runs/e54-pm-20261201.log`): the write was acknowledged
(status 0), and still no clock (status 3, `STAT` 0x0008).

## E55: The stock power-up order, from a cold boot (2026-12-01)

**Why.** E53 and E54 ran from RAM: a warm start that inherits what the
installed image left. In particular:
- GP5 was already high, so it never rose after the regulators came on;
- the codec's registers and the DMA mapping were left as BASE3 set them.

A power-up sequence can only be judged from a cold boot. E52's capture also
shows the stock firmware pulsing GP5 just before its codec set-up:
`OLAT` 0x00, then 0x20, 2 ms apart.

**Image.** `AUDIO1.OP1` (package sha256 1d656224…), gated and released.
From a cold boot, after the panel:
1. the stock audio pins;
2. PG1 high;
3. power manager register 1 = 0xFE, then 100 ms;
4. GP5 low, 20 ms, GP5 high, 50 ms;
5. the codec's set-up and E43's one-second clock measurement.

The GP5 writes are TE-BOOT's (E3) and E44's entries. Installed through
TE-BOOT, with the unit switched fully off first.

**Result** (cold boot, 2026-12-01; log
`local/hardware-runs/e55-cold-20261201.log`, not a RAM run):
- PG1 high and the power manager's write were both acknowledged.
- **Still no clock:** status 3, no word in either direction, `STAT` 0x0008
  (the transmit FIFO full, never clocked out).

Every set-up step the capture and the static reading show is now copied, in
the stock order, from a cold boot. What's missing is something neither
sees:
- the stock firmware's start-up before plugins load, in its encrypted L1
  code;
- registers outside the tap's list;
- or a fault in the measurement itself.

## E56: Knockouts inside the stock firmware: which signal does its audio need? (2026-12-01, built)

**Why.** Copying every stock set-up step we can see, from a cold boot, gave
no clock (E55). Work backwards instead: in the stock firmware, where audio
works, switch one candidate at a time to its TE-BOOT and JimOS state, and
see whether the audio stops. That also shows the "is it running" test
works where audio is known to run.

**Tool.** `jimos.bustap` 0.2.0 (local, S9; the owner's approval,
2026-12-01). 20 s after start, with the tap logging, it does three steps in
order of risk:
1. PG1 low, then high;
2. expander 0x27 `OLAT` 0x00, then 0x20 (GP5 low, then high);
3. the power manager's register 1 = 0xF0, its power-on value and the state
   under TE-BOOT, then 0xFE.

Each value is held 300 ms. Before, during and after, it counts how often
the audio DMA's current addresses move in 20 ms. In the stock mapping that's
DMA1 for SPORT0 transmit and DMA2 for receive. Every value written is one
the stock firmware or TE-BOOT uses on this board. The I²C writes go through
the stock driver, so the tap logs them and whatever the stock firmware does
in response. The results go to `mods/jimtap/knock.txt`, written after every
step.

**Result** (on the unit, 2026-12-01; `local/captures/knock-20261201.txt`):
**none of the three stopped the stock audio.** Both DMA channels moved
20/20 before, during and after every knockout. The owner heard one blip
from the speaker.

Two corrections follow.
- **`SPORT0_STAT` 0x0008 is normal while the stock audio runs.** E43–E55
  read it as "never clocked out".
- **E43–E55's measurement was broken.** TE-BOOT's start-up maps SPORT0
  receive to DMA channel 2 and transmit to channel 1 (`DMA1_PMAP` 0x4000,
  `DMA2_PMAP` 0x3000, `DMA3_PMAP` 0x2000, `DMA4_PMAP` 0x1000, in its trace),
  and the stock firmware keeps that mapping. The measurement counted on
  channels 3 and 4 with the default mapping assumed. On the unit those serve
  other peripherals, so it read zero whatever the codec did. op1emu models
  SPORT0 on channels 3 and 4 regardless, which is why it worked there.

  So E43–E55 never showed that the codec lacks a clock, and the
  hypotheses they produced (PG1, the regulators, GP5) were chasing a
  measuring fault. JimOS's audio path (E48) has used channel 1 for SPORT0
  transmit all along, the right one.

## E57: The measurement on the right channels, then sound (2026-12-01, released)

**Change.**
- The clock measurement uses DMA channels 2 (receive) and 1 (transmit),
  mapped explicitly as TE-BOOT maps them.
- If it sees the clock, `jimos-os` turns the codec's outputs on
  (headphones at −24 dB: R2 0x161, R5 0x000, R6 0x007).
- Then it enables the speaker amplifier as the stock firmware does: 0x58
  register 1 = 0x23, then 0x43. 0x43 is a new allowlist entry, seen on the
  bus in E52.
- The keyboard then plays the sub engine (E48).

**Package.** `AUDIO2.OP1` (package sha256 9363d1c8…), gated and released.
In op1emu the measurement now counts nothing (SPORT0 is modelled on
channels 3 and 4), so the emulator doesn't exercise the outputs path.

**Result** (cold boot, 2026-12-01; log
`local/hardware-runs/e57-audio2-20261201.log`): **still no clock**, now
measured on the right channels.
- Status 3: no words received or transmitted in 1000 ms. The outputs and
  amplifier stayed off.
- `SPORT0_STAT` 0x0040: transmit overflow. The DMA on channel 1 fills
  SPORT0's transmit FIFO (the mapping works), and nothing clocks it out.

Unlike E43–E55, this is a real negative. Taken with E56 (the stock audio
survives losing PG1, GP5 and the regulator enables), the difference lies
in the codec's own set-up or on the processor's side of SPORT0.

## E58: JimOS's codec set-up inside the stock firmware (2026-12-01, built)

**Why.** Under JimOS no clock reaches SPORT0 (E57). Either the codec isn't
producing one (its set-up) or it doesn't reach the port (the processor's
side). Run only JimOS's codec half inside the stock firmware, whose
processor side is known to work.

**Tool.** `jimos.bustap` 0.3.0 (local; S9, the owner's approval,
2026-12-01). 20 s after start it sends codec writes through the stock I²C
driver, then checks whether the stock audio DMA (channels 1 and 2) still
moves. Four variants, each starting with the codec's reset:
1. JimOS's exact sequence: R6 0x017, R4 0x012, R5 0x008 (DAC muted), R7
   0x04E, R8 0x022, then 200 ms, then R9 1.
2. The same, then R6 0x000 (everything powered).
3. JimOS's values in the stock order and timing (E52).
4. The stock firmware's own sequence (E52), the control. It leaves the codec
   as the stock firmware does at start, with the headphone volume muted until
   the knob moves.

Results go to `mods/jimtap/knock.txt`.

**Result** (on the unit, 2026-12-01; `local/captures/transplant-20261201.txt`).
The audio DMA's moves in 20 ms, each variant after a codec reset:

| Variant | Transmit | Receive |
|---|---|---|
| 0, stock, before | 20/20 | 20/20 |
| **1, JimOS's exact sequence** | **0/20** | **0/20** |
| 2, JimOS's, then R6 0x000 | 20/20 | 20/20 |
| 3, JimOS's values, stock order | 20/20 | 20/20 |
| 4, the stock sequence | 20/20 | 20/20 |

**JimOS's codec set-up stops the stock firmware's own audio,** and one
write restores it: R6 0x000. With R6 0x017 the line input, mic, ADC and
outputs are powered down, and in master mode the codec then makes no clock
at all. JimOS's processor side was never the problem. Neither were PG1,
GP5 or the regulator enables (E56).

## E59: The stock R6, from a cold boot (2026-12-01, released)

**Change.**
- The codec's set-up uses R6 0x010: everything on but the outputs, as the
  stock firmware does.
- Turning the outputs on writes R6 0x000.
- Both values are new allowlist entries, seen on the bus in E52.
- Everything else is as in E57: the measurement on DMA channels 1 and 2;
  if it sees the clock, the outputs (headphones at −24 dB) and the speaker
  amplifier come on, then the keyboard plays.

**Package.** `AUDIO3.OP1` (package sha256 20ffdb5d…), gated and released.

**Result: sound** (2026-12-01; logs `local/hardware-runs/e59*.log`). From AUDIO3
(cold boot) and RAM runs over it:

1. **The codec clocks.** Received words counted by the core: 88,199 in
   1000 ms, which is 44.1 kHz stereo. E58's R6 was the fix.
2. **The transmit DMA starved after two words.** Two channels were mapped to
   SPORT0 transmit: channel 1 (the audio driver's `PMAP` 0x4000) and
   channel 4 (the chip's default). Receive was the same, channels 2 and 3.
   - **Correction to E56:** TE-BOOT's remapping (channels 1 and 2 to SPORT0)
     happens on its menu's path in op1emu. An application booted directly
     keeps the chip's default map, SPORT0 on channels 3 and 4. So E43–E55's
     measurement *was* on SPORT0, and their "no clock" was real. The cause
     was E58's R6.
   - The stock firmware remaps the channels for itself, which is where E48's
     channel 1 came from.
   - The audio driver now uses channel 4, the default, and sets channel 1
     back to its own default.
3. **Crackle:** with halves of 128 frames (2.9 ms), the main loop rendered
   late while the screen redrew (18 late blocks in a short session).
   - Halves of 512 frames (11.6 ms) fixed it by ear, with a few late blocks
     left.
   - With the ring in SDRAM, its DMA and the core's writes brought back the
     picture shifts (E40). The ring moved to L1 data bank A. Its 10 KB came
     from the panel's start-up script, moved to a loaded SDRAM section
     (`.sdram_rodata`) because it is read once at power-on. The gate's panel
     compare passes, so the script loads and plays as before.
4. **On the unit, the owner played the keyboard:** "sounds and looks great"
   on the speaker, no crackle, no picture shift. **JimOS makes sound on the
   OP-1.**

Still to do: render from the DMA's interrupt (M3.7), so drawing can never
make audio late. The late counter still rises a little while playing.

**Tooling from this session:**
- `scripts/check.sh` is two tiers. The default (about 2 s) adds the
  Blackfin build. `--device` runs the simulator tests in parallel (157 s
  down to 100 s).
- `jimos run` builds and runs the safety checker first, and refuses if
  either fails. Twice, a failed build behind a pipe had sent the previous
  image.
- `jimos log --for N` follows the log for N seconds.

## E60: Audio rendered from the DMA's interrupt (M3.7) (2026-12-01)

**Why.** Rendering from the main loop, any long step (a screen redraw, an
I²C poll) could make a block late (E59).

**Change.**
- **`crt0.S`:** `main` runs at IVG15, the lowest priority, so interrupts can
  preempt it.
  - The boot ROM enters in its reset context, which nothing preempts. A RAM
    run enters from the previous image.
  - Either way: EVT15 points at `main`'s entry, IVG15 is unmasked and
    raised, and `RTI` leaves the current level. `main` then pushes `RETI`,
    so interrupts nest.
  - Logged on the unit and in op1emu: `IPEND` 0x8000.
- **The audio DMA** (channel 4) runs a two-row autobuffer, one row per half
  of 512 frames, with an interrupt at each row's end (`DI_SEL`).
  - Peripheral interrupt 17 is routed to IVG11, as the stock firmware routes
    its audio DMA (E52: its channel 1, interrupt 28, at IVG11).
  - The handler clears `DMA_DONE` and renders the half that just finished.
  - The main loop no longer renders.
  - The keyboard reaches the engine through the core's single-producer,
    single-consumer queue (volatile indices, compiler barriers), which is
    safe from an interrupt.
- **op1emu patch 0015:** DMA channels 4–6 raise SIC interrupts 17–19.
  Upstream binds only channels 0–3 (op1emu's own table: DMA3 is 16), so the
  interrupt never came there. With the patch, `tap c4; e4; g4` comes out of
  SPORT0 at −18.9 dBFS peak, as in E48.
- **Bug found on the unit.** At the end of the second row, the DMA's
  address points just past the ring, about to wrap. Read as the second
  half, every other render was of the half about to play: 484 of 968
  late. Fixed. Now 861 blocks in 10 s (86.1 a second), 0 late.

## E61: Input over USB, the audio load, and 128-frame halves (2026-12-01)

**Input injection** (SAFETY.md S5's developer commands).
- Vendor request 6 carries one event: the action in value (0 key down,
  1 key up, 2 encoder turn), the turn's detents in index, and the name as
  data (op1emu's names, looked up with the core's own table).
- `jimos-os` queues the event, and the main loop feeds it to the OS like a
  real one.
- On the Mac: `./jimos do "down c4; wait 300; up c4; tap e4; turn enc1 5"`.
  An unknown name is refused, and the tool says so.
- On the unit, a chord, three notes and encoder turns played: peak about 23%
  of full scale, 0 late. On-device audio tests no longer need the owner's
  hands.

**The audio load.** The interrupt counts its own cycles. Every 10 s the log
gives the mean and worst render, in thousandths of a half's time.
- With 512-frame halves and a 4-note chord: 3.3% mean, 6.9% worst.
- **With 128-frame halves** (2.9 ms each, about 6 ms of latency), under 20 s
  of chords, runs and encoder turns that redraw the screen: **10.8% mean,
  17% worst, 344 blocks a second, 0 late.** Rendering from the interrupt
  (E60) makes the small buffer safe that E59 had to give up. The fixed cost
  per block grows as blocks shrink, and the headroom is still wide.

## E62: A faster start-up (2026-12-01)

Removed from `jimos-os`'s start-up, their questions answered:
- the 0x4A codec probe (E46: absent);
- the R0 write test (E49: writes take);
- the one-second clock measurement (E58, E59: the clock is understood);
- the core clock counted against USB frames (E49: 400 MHz).

The codec's clock is now checked for 50 ms. On the unit: **4,410 words,
exactly 44.1 kHz stereo.** The outputs and amplifier come on only if it
clocks, as before. PG1 and the power manager's enables stay, because the
stock firmware does them. They were never shown necessary, but they're
approved and harmless. Start-up is more than 2 s shorter. Audio after it:
peak 18%, 0 late.

**Release.** `SOUND2.OP1` (package sha256 6bebae91…): E59–E62, gated after
the full checks. To check on the unit with a cold boot: start-up's drop to
IVG15 from the boot ROM's reset context. op1emu boots it that way
(`IPEND` 0x8000), but the unit has only run it from RAM so far.

**On the unit** (`SOUND2.OP1` installed, cold boot, 2026-12-01): start-up's
drop to IVG15 works from the boot ROM's reset context. The codec clocked
(4,410 words in 50 ms), and the outputs and amplifier came on. A chord sent
with `jimos do` rendered at peak 21%, 0 late, 2.0% mean audio load (5.4%
worst). SOUND2 is the unit's installed image.

## E63: Keys by interrupt (negative), the RAM-run loader overwriting itself, the screen shift while playing (2026-12-01)

**Keys by interrupt: PG0 is not the key line on this unit.** The plan was the
stock firmware's: the expanders' INT through 0x22 to PG0, its falling edge on
GPIO interrupt A (peripheral interrupt 40, IVG12). On the unit no key
interrupt ever came: PG0 showed the expected settings (INEN, MASKA, POLAR,
EDGE), but no edge was latched. 0x22's set-up read back as GPINTEN FF FF,
DEFVAL 0F 00, INTCON 0F 00, IOCON 60 60 (INT mirrored, active-low push-pull).
A diagnostic then sampled PG0 by level on every main-loop pass while the owner
played keys and turned encoders for minutes: **0 level changes, low 99.9% of
samples.** Whatever the stock firmware's PG0 interrupt is for, the key
expanders' INT does not reach it. Keys stay polled: 0x22 every 5 ms, as
E38-E62. With the interrupt attempt in between, the keys felt 300 ms late and
missed hits; with polling the owner found them quick. The interrupt work is
kept out of the tree (no PG0 interrupt setting was ever committed, so S8 is
unchanged).

**The RAM-run loader overwrote itself.** E63 changed the loader (ramrun.c:
every even-sized block by memory DMA, not core byte stores into SDRAM, which
could starve the video). From then on every RAM run from SOUND2 hung, and its
8 s watchdog restarted the unit into SOUND2. The cause: the loader runs from
`.ramrun_text` at 0x02C00000, and the new image has a block for that very
address. While the loader's code was the same in every image, overwriting it
wrote identical bytes. Once it changed (632 to 680 bytes), the old loader
overwrote itself mid-copy. Reproduced in op1emu (SOUND2 booted, the image
RAM-run over USB/IP: it never connected); the image run by its own loader was
fine, which is why the first emulator test missed it.

Fix (op1.ld, ramrun.c): `.ramrun_text` is loaded at 0x02C01000, clear of
where SOUND2's loader runs, and linked to run at 0x02C08000. Before the jump
the image copies it there (and flushes those instruction lines). No image
loads into 0x02C08000, so however the loader changes, loading can't overwrite
the loader that is running. In op1emu: SOUND2 to the new image, then the new
image to itself; both ran. On the unit: SOUND2 to the new image ran.

**The screen shift while playing.** SOUND2 itself logged `PPI_STATUS` 0x2800
(UNDR) while the owner played. It is E40's cause again: uncached core
traffic to SDRAM beside the video DMA. `.sdram_bss`, the core's state, was
still in SDRAM, and in it the UI kit's record of what is drawn (`items`,
5.6 KB) is rewritten at every tile of every redraw. Playing means redraws.
Moved: `.sdram_bss` (6.6 KB) now goes to L1 data bank A, after `.bss`
(12 KB of the bank's 16 KB used). The only core writes left in SDRAM are the
log ring and the USB staging buffer.

Seen on the unit: a RAM run of this image from SOUND2 already started with
UNDR set. SOUND2's loader copies blocks into SDRAM with core byte stores
(the image's own loader no longer does). The flag latches and the shift
stays, so playing after it showed nothing either way.

**Release.** `SOUND3.OP1` (package sha256 9a484b31…): SOUND2 plus the
loader fix and the core's state in L1; keys polled. To check on the unit
from a cold boot: does the picture stay put while keys are played hard, and
do RAM runs from it now load without a shift?

**On the unit** (`SOUND3.OP1` installed, cold boot, 2026-12-01): the owner
played keys and encoders (70 events). `PPI_STATUS` stayed 0x0800 (FT_ERR, the
baseline) with no UNDR, the picture didn't move, and audio had 0 late. Then a
RAM run of the same image from SOUND3, its loader copying by memory DMA,
started with 0x0800 too: no underrun at load. SOUND3 is the unit's installed
image.

## E64: Screenshots over USB (M3.5) (2026-12-01)

**Change.** Vendor request 7 (device to host; reads only) returns what the
running image shows: `jimos screenshot OUT.png --target device` (or
`--target emu`, op1emu's USB/IP port).

- Position 0xFFFFFFFF gives the screen's width and height. Any other position
  is a byte offset into the screen, column by column.
- Each reply is up to 64 bytes and never runs past a column's end.
- A column is one stored line of the panel's rotated frame, so a reply is 16
  contiguous 32-bit reads of SDRAM. That is E40's lesson: no run of scattered
  core reads beside the video. The host undoes the rotation and writes the
  PNG (no new dependency).
- The frame is read while it may be redrawn, so a shot taken while the screen
  changes can mix two frames.

**Result.** op1emu: the home screen, the right way up and in the right
colours, in 0.1 s. Unit (RAM run from SOUND3): 320x160 in 0.3 s (1,601
requests). `PPI_STATUS` stayed 0x0800 through three shots, so reading the
frame didn't disturb the video. After `jimos do "turn enc1 10; turn enc3
-8"` the shot showed 60 and 42 and the status line "ENC3 42": live state.

## E65: The volume knob (M3.9) (2026-12-01)

**Evidence (E52's captures).** 0x54 is read as register 0, 2 bytes, and
never written. The values run from 0x0160 to 0x0EA0, always with a zero low
nibble: an 8-bit ADC result in bits 11–4 (TI ADC081C021's layout, its default
address). The knob reads 0x16 to 0xEA. The stock firmware writes the codec's
headphone volume (R2/R3) only at start-up, +2 dB at the end. While its knob
turned, it wrote no register at all, so its volume is a gain on the samples.

**First try (wrong, on the unit).** The knob set codec R2 in 1 dB steps
(−60 to 0 dB). The owner found:
- the direction backwards (0x16 is the knob fully *up*);
- the speaker didn't follow (R2 is the headphone amplifier only);
- clicks as it turned (1 dB steps with no zero-cross);
- a dB-linear taper too quiet for most of the travel.

**Change.**
- `volume.c` reads 0x54 every 20 ms (a read cited E52; no writes) with
  2-count hysteresis.
- The gain is Q15 and rises with the square of the knob's travel (half way
  −12 dB, a quarter −24 dB).
- `jim_op1_audio_set_gain` sets it, and each 128-frame render ramps from the
  last gain to the new one, so nothing steps.
- At the first read the headphones go to 0 dB, once: the most SAFETY.md S4
  allows (the stock firmware's +2 dB is above it). The allowlist gains R2
  0x79 only.
- Audio starts silent and fades in to the knob's level.

**Result (unit, RAM run from SOUND3).** The knob sweeps 234 to 22, gain 0 to
32767. The owner: smooth, no clicks, the speaker and the headphones both
follow it, and the loudness at the top is fine. Audio 0 late; no PPI
underrun.

## E66: The battery gauge (M3.10) (2026-12-01)

**Evidence.** E52's captures show the stock firmware at 0x64 (an LTC2941
coulomb counter, per op1hacks' board notes):
- it reads control (register 1) and finds 0xE0 already there: the gauge runs
  from the battery and keeps its setting;
- it writes 0xE0 anyway;
- it then reads registers 0–3 (status, control, the 16-bit count,
  big-endian) every 8 s;
- the counts were 0xD57C–0xD617, rising while charging.

Opus's notes on the stock callback: on an overflow of the count it switches
to a coarser prescaler (control 0xF0), rewrites the counter, and keeps a
learned full mark ("battmax") in its own memory. So the count alone is not a
percentage.

**Change (reads only).** `gauge.c` reads status (1 byte), control (1 byte)
and the count (2 bytes, register 2) every 8 s and logs them, with the change
since the last read (charging or draining).

The first run on the unit read status 0x80, then 0x80 for "control" and 0x80E0
for "count": every read started at register 0. The LTC2941 starts again from
register 0 after a stop, and the driver's reads (as TE-BOOT's, E25) write the
register address, stop, then read. For 0x64 only, `twi.c` now joins the two
with a repeated start (`TWI_MASTER_CTL` RSTART), as SMBus devices expect.
Every other device's reads are unchanged.

**Result (unit, RAM run from SOUND3, on USB).** Status 0x80, control 0xE0,
count 0xD63D, steady over 16 s: in the stock firmware's range.

**Open: a percentage.** It needs a reference: the count at full and how many
counts a full charge holds. JimOS can't keep a learned mark across power-offs
(it never writes NAND). The options, for the owner:
- set the counter at a known point (a gauge write, which needs evidence and
  approval);
- work out the count's scale from the sense resistor and the 1,800 mAh
  battery;
- log a full charge and discharge to measure it.

## E67: A battery percentage, estimated (M3.10) (2026-12-01)

**The owner's choice:** an estimate from the count's scale now (E66's second
option), with the proper job kept as a task (m3-hardware-baseline.md, 3.10b).

**The estimate** (`jim_gauge_percent`, gauge.c). The LTC2941 data sheet
couldn't be fetched (analog.com timed out), so every constant here is
unverified:
- the prescaler M is 2^(control bits 5–3), so 16 for 0xE0;
- a count is 0.085 mAh × (50 mΩ / R_sense) × M / 128, with R_sense taken as
  50 mΩ;
- full is 0xFFFF (Opus's notes: the stock firmware charges up to it, then
  rescales);
- the battery holds 1,800 mAh (op1hacks).

The percentage is 100 − (0xFFFF − count) × LSB / 1,800 mAh, held between 0
and 100. All of it is integer arithmetic (the worst product, 65,535 × 85 ×
128, fits in 32 bits).

**In the OS.** `jim_hal_battery_percent()` (jim/hal.h) returns 0–100, or −1
when the platform has none: the simulator and the tile test. The header
shows it, dimmed, in its middle (`jim_ui_header_battery`, noted as
`header.battery`), only when it's known. So no simulator golden changed.

**Result (unit, on USB).** Count 0xD63D, control 0xE0: about 94%. The
screenshot over USB shows "94%" in the header. It updates at the next
redraw, not by itself.

**Release.** `SOUND4.OP1` (package sha256 9a09eed0…): SOUND3 plus E64–E67
(screenshots over USB, the volume knob, the battery gauge and its estimate),
gated after the full checks (`check.sh --device`).

**On the unit.** Copied to TE-BOOT's upload disk with S5's procedure (sha256
matched), installed by TE-BOOT, cold boot. Log: the knob read at boot (234,
fully down, gain 0) and followed after (232: gain 2); battery "count D63C
~94%"; audio late 0; `PPI_STATUS` stayed at its baseline 0x0800 while keys were played (the
DMA half alternated 0008/0009; no underrun). The screenshot over USB (0.6 s) shows "94%" in the header.

## E68: The screensaver, and redrawing only what changed (M3.13) (2026-12-01)

**Ask.** The owner: a screensaver instead of a blank screen, "old DVD logo
but JimOS bouncing around".

**Change.**
- After 30 s without input (E47's timing and wake-up kept), the screen goes
  black except for "JIMOS" (scale 4). It drifts a pixel along each axis every
  40 ms (25 steps a second), bounces off the edges of the safe area, and takes
  the next encoder colour at each bounce. Its starting point and direction
  depend on the uptime. It replaces E47's dim dot, and nothing stays lit in
  one place. Recorded as `screensaver`.
- `jim_hal_present_area(rect)` (core/hal): only part of the scene changed.
  - The device redraws just the 32 x 32 tiles the rectangle touches, rounded
    out to whole tiles.
  - The simulator redraws just the rectangle, so a scene that leaves stale
    pixels outside it shows them, and the goldens catch it.
  - The OS passes the union of the logo's old and new bounds.
- On the device, the 10 s audio line now also gives the slowest present
  since the last report (`draw N us`) and the PPI half of the status
  (`ppi`). The "PPI/DMA status" line is logged only when the PPI half
  changes: the DMA half toggles at every present.

**Result (simulator).** `tests/ui/screensaver.jss`:
- goldens at the start and 2 s later (it bounced off the right edge and
  changed colour);
- every item inside the safe area after another 60 s;
- the wake-up behaves as before.

The 2 s golden is identical with partial redraws (no trails).

**Result (unit, RAM run).**
- A full present of the shell takes 8.1 ms; the saver's first full frame
  3.5 ms; each partial step at most 0.75 ms.
- Screenshots over USB, 3 s apart, show the logo moving and changing colour,
  with no trails.
- `PPI_STATUS` read 0x2800 throughout, but it was inherited: the flag is
  sticky and a RAM run doesn't clear it (JimOS only reads it).

**Correction to SOUND4's note.** In SOUND4's session the flag was still 0x0800
at 11.6 s and already 0x2800 by 40.7 s (the ring had dropped the line in
between). In that window the owner played hard (audio load 231/278 per mille
at 50 s), and I took two screenshots over USB. So "no underrun" held only for
its first 12 s, and the source of the later underrun is not known. It needs a
measurement from a clean boot: after the next cold boot, play for a while
with no screenshots, then take screenshots, reading `ppi` between the two.

## E69: The crash report (M3.2) (2026-12-01)

**Goal.** When JimOS fails, say what happened and where, after the restart,
on screen and over USB. Before this, a crash froze the picture and nothing
else.

**Change** (platform/op1/src/crash.c, crash_entry.S, crash.h):
- **Exceptions and hardware errors.**
  - The EVT3 and EVT5 entries save every register without touching the
    stack: USP holds P0 meanwhile.
  - They then move to a 1 KB stack of their own in `.persist`.
  - `jim_crash_handle` fills a 256-byte record in `.persist.4crash`:
    - kind, registers, SEQSTAT;
    - the PC (RETX or RETI);
    - uptime;
    - the image's identity (an address in it);
    - the CPLB fault addresses;
    - 32 stack words;
    - a check word.
  - It logs a line and restarts through the watchdog, so it goes through
    TE-BOOT and COM still opens TE-BOOT's menu.
  - IVG5 (hardware errors) is unmasked only if none is latched already.
- **Hangs.**
  - The installed image now arms the same watchdog the RAM-run loader arms
    (8 s, reset mode, E45). The main loop already fed it.
  - The NMI mode, which could say where the hang was, is untested, so it
    isn't used. Instead the audio interrupt notes the PC it preempted
    (`alive.main_pc`).
  - A boot that finds `alive` still marked running treats the last run as
    hung. That holds only with SWRST's watchdog flag set, and only when no
    newer crash record exists. A restart request or a hand-over to a RAM run
    marks `alive` clean first.
- **The audio stopping.** The main loop restarts with a record if the audio
  interrupt hasn't rendered for 2 s while the codec clocks.
- **The next boot.**
  - It logs the record (three lines) and shows a crash page (core:
    `jim_os_crash`, simulator: `crash LINE | LINE`, `tests/ui/crash.jss`). The
    first input closes the page.
  - Vendor request 8 serves the record.
  - `jimos crash` decodes it. It finds the ELF that crashed by its identity
    and names addresses from the symbol table (the images have no debug
    information).
- **Layout.**
  - `.persist.4crash` comes after the log, so earlier images' addresses
    stay put.
  - Its first 32 bytes are kept clear: SOUND4's loader writes its `zero`
    word right after the log.
- **Test images**, never installed:
  - `jimos-os-crashtest`: a misaligned 32-bit read at 5 s. It has to be in
    assembly; from C, GCC split the misaligned read into two aligned halves,
    so the first try didn't fault.
  - `jimos-os-stalltest`: masks IVG11 at 5 s.

**Result (unit, RAM runs, SOUND4 installed):**

| Test | Log at the crash | Next image's report |
|---|---|---|
| crashtest | "exception, SEQSTAT 00000024 PC FFA03E3A", "restarting"; the unit came back in SOUND4 | jimos-os, RAM run: the crash page; `jimos crash`: misaligned data access, PC main+0x5e2 in jimos-os-crashtest.elf (found by identity), P1 = FF80038A (the odd address) |
| hangtest | hangs before the main loop; the loader's watchdog restarted it into SOUND4 | "no clean restart: hung, or power", main loop at main+0x220 in jimos-os-hangtest.elf |
| stalltest | 2 s after the mask: "audio stopped ... PC FFA03E96", restart | not checked |

SWRST read 0xC000 at start after these watchdog restarts: the watchdog (bit
14) and software (bit 15) reset flags. A RAM run straight after read 0x0000,
so reading SWRST clears it. The image that boots first after a reset sees
the flags. Hang reports require bit 14, which tells a hang from a quick power
cycle (SDRAM can keep `alive` through one). Still to confirm: a cold boot
reads 0.

**Not tested.**
- The installed image's own watchdog: it starts only on a cold boot, so it
  will be tested once installed.
- A hardware error, since nothing raises one on purpose yet.

## E70: Charging, shown (M3.11) (2026-12-01)

**What the data sheet says** (`local/datasheets/adi/LTC3576.pdf`, Table 3
and Table 6). The power manager charges the battery by itself. Register 3's
bit 7 disables the charger, and its reset value is 0, so charging is on.
Register 2's bits 1–0 set the USB input current limit:
- 00 (reset): 100 mA;
- 01: 1 A;
- 11: 500 mA.

TE-BOOT writes register 2 = 0x00, then 0x03, in its panel sequence. JimOS
replays that sequence, so it runs on 500 mA from USB, as TE-BOOT does. The
stock application writes register 2 with values worked out at run time,
perhaps 1 A from a wall charger. JimOS writes nothing new to the power
manager.

The LTC3576 has no readable status. Its CHRG pin is the charge indicator,
and how it is wired on the OP-1 is unknown. So JimOS judges charging from
the gauge.

**Change.**
- `jim_gauge_charging()`: 1 when the gauge's count rose between its last
  two reads (8 s apart).
- `jim_hal_battery_charging()`; the simulator's `battery PERCENT [charging]`
  command.
- The header shows "94%+" while charging.
- The OS reads the battery every second and redraws when the percent or the
  charging state changes. Before, it waited for the next redraw (3.10b
  item 5).
- Session test `tests/ui/battery.jss` with its golden.

**Result (unit, RAM run, USB in).** The header showed "94%" at once, with no
input, and no "+". The count has held at 0xD63C for over an hour on USB.
That fits a full battery whose charge has ended: the LTC3576 stops at the
end of charge and starts again only 100 mV below float. So the 94% estimate
probably reads low (3.10b).

**Still to measure.** The count rising under JimOS from a part-charged
battery: run the unit on battery for a while, then plug in USB.

## E71: Instruments for the power switch (M3.12) (2026-12-01)

**What is known** (E18, E33).
- On battery, the switch turns the unit off in hardware.
- With USB in, TE-BOOT (menu or upload mode) turns off when the switch moves
  off, and USB power then boots it again.
- A JimOS image keeps running.
- TE-BOOT reads no port F or G pin when it happens. PG0 belongs to the keys
  (E33). Port H and the interrupts weren't traced, and op1emu doesn't model
  the switch.
- E33's image predates the key driver, so nobody has checked whether the
  switch reaches an expander pin.

**Change (reads only).** The key driver logs ("keys: unmapped pins of 0xNN
changed MMMM, now VVVV", at most 200 lines a run) when these pins change:
- pins of 0x23–0x26 that map to no key;
- pins of 0x22 that no encoder or interrupt line uses;
- the panel power expander 0x20's pins, every 100 ms, except A6/B6 and
  A7/B7, which move on their own (docs/hardware/keys.md).

**Result (unit, RAM run, idle).** A single line: 0x20 bit 2 at 0.4 s. Nothing
after that.

**The experiment (needs the owner).** With USB in and JimOS running:
1. Move the switch off, wait 10 s, then move it on again.
2. `./jimos log --target device --once`.

What could show up:
- an unmapped pin: the switch is readable, and JimOS can act on it;
- "gauge read failed", or the count changing direction: the switch cuts the
  battery side;
- nothing: the switch acts only in hardware, and TE-BOOT's turning off comes
  from the power manager's state, which differs under JimOS.

Turning the unit off while USB powers it likely means putting the LTC3576's
USB input in suspend (register 2, bits 1–0 = 10: 500 µA). The stock
application writes register 2 with values it works out at run time. That is a
power-device write: it needs evidence and the owner's approval (S4) first.

**Release.** `SOUND5.OP1` (package sha256 d5c989a8…) is SOUND4 plus E68–E71:
- the screensaver;
- the crash report and the installed image's watchdog;
- charging shown;
- the switch instruments.

It is gated: the full checks passed (`check.sh --device`), and the emulator's
cold boot reaches the shell. Waiting for the owner to install it and cold
boot, which checks:
- `ppi` from a clean boot, through the screensaver and then playing;
- SWRST reads 0 on a cold boot, with no false crash page;
- the installed image's watchdog;
- the switch experiment (E71).

**On the unit (SOUND5, cold boot).** The copy used S5's procedure (sha256
matched); the owner held COM through a restart request. The owner left the
screensaver running for a while, then played music for about a minute.
- **No underrun.** UNDR is sticky: in SOUND4's session it held 0x2800 for
  good once set. Here the 10 s lines read `ppi 0` while playing, then
  `ppi 0800` once idle; there was never a 0x2000 bit. So neither the
  screensaver nor playing underran from a clean boot. That makes the most
  likely cause of SOUND4's late underrun the two USB screenshots I took
  during play (to recheck: screenshots while playing, reading `ppi`).
- **The cost of a full redraw while playing:** 13.4 ms, against 8.1 ms
  idle. The audio interrupt preempts it at 21–27% load; audio late 0.
- **No false crash after a cold boot.** `jimos crash`: no valid record. The
  power-off cleared SDRAM, so the old record went too, and no hang was
  invented.
- **The screensaver** was running when shown over USB (green logo).
- **Lost:** the boot's first 100 s (SWRST, the screensaver starting). Debug
  "input" lines from playing filled the 16 KB log ring. A larger ring or
  quieter input logging is worth doing.

**Result (unit, SOUND5, USB in, 2026-12-01).** The owner moved the switch
off, waited 10 s, then moved it on, while the log was followed live
(through t ≈ 245–304 s). Nothing changed:
- no unmapped expander pin, on 0x20 or 0x22–0x26;
- the gauge kept answering (no failed read): status 0x80, count 0xD63C,
  change 0;
- audio and display ran on (late 0, `ppi` 0800).

So the switch reaches no expander, and it leaves the gauge powered and its
count still. What's left:
- a port pin JimOS doesn't read. Reading one needs its input buffer on: a
  pin setting write, which needs the owner's approval (S8);
- an interrupt source (SIC_ISR, which can be read without that);
- the power manager's own state. Its CHRG pin and its switching between USB
  and battery can't be read over I²C.

## E72: The power switch and the interrupt controller (M3.12) (2026-12-01)

**Change (reads only, jimos-os).** Every main-loop pass reads SIC_ISR0 and
SIC_ISR1: each peripheral's raw interrupt line, masked or not. A bit that
starts moving is logged once, with the time.

**Baseline (unit, RAM run on SOUND5).**
- At start: ISR0 = 0x00000040 (bit 6, the PPI's error line, set throughout:
  FT_ERR) and ISR1 = 0x00000003.
- Moving within the first 0.3 s: ISR1 bit 20, and ISR0 bit 15 (DMA0, the
  video).
- Nothing after that.

**Result.** The owner moved the switch off for 10 s and back on, with USB in
and the unit idle. No new bit moved, no expander pin changed (E71), and the
gauge read on as before. The unit showed no reaction, and the image kept
running (no restart in the log).

So with USB in, the switch reaches the processor nowhere JimOS can see: not
the expanders, the gauge, or any interrupt line. What's left:
- a port pin with its input buffer off, as all but PG0 are. Reading it
  needs an INEN write (S8, the owner's approval);
- the switch working purely in hardware on the battery side, with TE-BOOT's
  shutdown under USB caused by some state of the board TE-BOOT leaves and
  JimOS doesn't. E33's image (before PG1 and the E54 regulator enables)
  stayed on too.

TE-BOOT's own code for port H and its interrupts hasn't been read yet
(static analysis, E18's gap).

**TE-BOOT's code, read statically** (`local/firmware-analysis`, not
committed). TE-BOOT has a factory test with steps like "Test %d. Move
powerswitch towards you." That step (SDRAM code 0x9A92–0x9B36) only reprints
its prompt until one of two flags is set:
- a byte at 0x01F007E0, written at 0x2D38 by a command handler: one case of
  a dispatch on command bytes whose other cases clamp screen rectangles to
  320 x 160. That looks like the factory host's protocol;
- a byte at 0xFF90763C, set by 0x9A7C. Its only call is at 0x2006, in a
  chain of tests on flag bytes (0xFF9065AC–AF).

Neither path reads a pin or a register for the switch. So the factory test
has the operator or the host confirm the move, which fits a switch that
works only in hardware. Why TE-BOOT turns off with USB in and JimOS doesn't
is still open.

## E73: The pin watch finds the power switch (M3.12) (2026-12-01)

**Change** (SAFETY.md S8, the owner's approval, 2026-12-01; committed on its
own first). `jimos-os-pinwatch`, from RAM only (gated with
`--diagnostic-inputs`; `mkpkg.py release` refuses it, checked):
- It turns on the input buffers of the GPIO inputs (function enable 0 and
  direction 0), clearing nothing. Only PG0, PG12 and PG13 qualify: every
  other pin of ports F, G and H is driven or belongs to a peripheral.
- It logs those pins' levels.
- On each PG0 edge, and every 250 ms, it reads every expander's INTF and
  INTCAP (approved reads, E3).
- Every 20 ms it reads all of 0x20's pins.

**Results** (unit, USB in, the owner moving the switch off and on three
times):

| Run | What changed |
|---|---|
| levels | PG0 went low for 5 ms at switch-off; at switch-on it toggled for about 0.6 s (bounce) |
| INTF/INTCAP | each time, 0x20 INTF = 0x0040: **GPA6 raised the interrupt** (INTCAP 0x00B1 off, 0x00F1 on) |
| 0x20's pins | **on: 0xE8F1; off: 0xA8B1**, held for the whole 15 s off. A6 and B6 are 1 with the switch on and 0 with it off |

PG12 and PG13 didn't move. PG0 is the expanders' shared interrupt line: 0x20
interrupts on A6's change and pulses it. JimOS's 5 ms poll of 0x22 clears its
own share, so E63 never saw it.

**So the switch is 0x20's A6 (and B6): 1 on, 0 off.** It can be read with an
I²C read JimOS already makes (the E71 poll of 0x20 every 100 ms). No pin
setting is needed. The pins docs/hardware/keys.md called "moving on their
own" (A6/B6) were this switch moving. With USB out, the switch cuts power in
hardware (E18). With USB in, nothing turns the unit off, so it is JimOS's
move to make.

## E74: Standby when the switch is off and USB is in (M3.12) (2026-12-01)

**Change.**
- `keys.c` reads the switch (0x20's A6) in its existing 100 ms poll of 0x20.
  A new position counts once three reads agree.
- `jim_os_power(on)` (core):
  - off: every held note is released, the screen goes black, input is
    ignored, and there's no screensaver;
  - on: the OS carries on where it was.
- Simulator command `switch off|on`; `tests/ui/standby.jss` with its golden
  (black, looked at).
- No new hardware write: the processor, codec and panel keep running. This
  is a software standby, not a power-off.

**Result (unit, RAM run, USB in).** The owner: it works as described. A held
note stopped and the screen went black at switch-off, keys did nothing, and
switching on brought the shell back as it was.

**Open: what TE does.** Not known yet. Leads:
- E33: with USB in, TE-BOOT really loses power at switch-off, then boots
  again from USB. So with USB in, a true power-off may not last on this
  board.
- E51: the stock application's power-manager setter for register 1 bit 1 (a
  regulator's I²C enable) is called from a power state machine around
  0x193Cxxx.
- The stock strings mention a "poweroff mode".
- Since E54, JimOS sets register 1 = 0xFE (all three I²C enables on), so its
  regulators stay on whatever their EN pins say. TE-BOOT runs with 0xF0 (no
  I²C enables). That may be why TE-BOOT goes off and JimOS doesn't, but E33's
  image, from before E54, stayed on too.

## E75: What the stock application does at switch-off, read statically (M3.12) (2026-12-01)

The stock application's disassembly was read, with nothing copied
(`local/firmware-analysis/disasm_vdk_sdram.txt`, base 0x01000000; the L1
input handler is partly scrambled). Addresses are given so the reading can
be checked.

**The stock firmware stands by in software too, the same way with or without
USB.**
1. **The switch.** On an interrupt from expander 0x20, the L1 input handler
   tests port A bit 6 and sets a run flag (0x01001C59). Inferred: it's
   written only in scrambled code.
2. **The main loop ends** (main 0x019EFEEC loops while the flag is set;
   0x19F0B96–0x19F0C06):
   - input callbacks are turned off;
   - the display is turned off: the PPI DMA interrupt masked, DMA0 left to
     go idle, then 0x20 OLATB bits 3 and 5 cleared. Inferred: those are the
     panel's power. Variants 0x1A4D4D4, 0x1A3A954 and 0x1961940;
   - PH9 is driven low (PORTHIO_CLEAR = 0x0200);
   - the USB current limit goes over to the host's negotiated value.
3. **Standby** (0x193EC40):
   - PLL_DIV 0x0005 → 0x0025, through the boot ROM's SysControl: the core
     clock drops to a quarter;
   - USB stays up;
   - it loops on sleeps while the switch is off;
   - while charging, it walks a pattern over expander 0x27's IODIR bits 0–4
     (inferred: a charging indicator);
   - every 100 rounds it reads the gauge.
   - No IDLE, no hibernate (VR_CTL is never written), and no power-manager
     write.
4. **Switch on.** PLL_DIV goes back, and the chip resets through the
   watchdog (0x1A88794): **a full restart**, not a resume. If the switch comes
   on again within 800 ms of going off, it also resets.

**The power manager is never used to turn off.**
- Register 1's bit 1 is cleared only:
  - after a TE-BOOT update ("Please restart your OP-1");
  - after "Missing content folder";
  - from a debug key.

  Bits 3–2 are never cleared.
- USB suspend (register 2 bits 1–0 = 10) is only the USB driver's answer to a
  host offering under 100 mA. The switch never selects it.
- Register 3 is never written, so the charger stays on.

**Correction to E51.** 0x1A1152C doesn't write register 0: its "bit 9" is the
PH9 pin set-up.

**For JimOS.** E74's standby is the stock firmware's design. What the stock
firmware adds on top:
- the panel's power off (0x20 OLATB bits 3 and 5);
- PH9 low;
- the core clock at a quarter;
- a charging indicator;
- a full restart at switch-on.

The first two are writes to the panel's devices and pins (S8: they must equal
TE-BOOT's, or need the owner's approval with this evidence).

## E76: Standby like the stock application's: the panel off, and a restart at switch-on (M3.12) (2026-12-01)

**Change** (SAFETY.md S8, amended and approved by the owner, 2026-12-01;
committed on its own first). At switch-off, after E74's standby:
- `jim_op1_display_stop()` stops the frame timers, the PPI and the video DMA,
  and waits for the DMA (at most 50 ms);
- `jim_hal_op1_panel_off()` writes 0x20 OLATB = 0x00, which turns off the
  panel's supply bits, and stops presenting.

At switch-on: `jim_op1_restart()`, through the watchdog and TE-BOOT, as the
stock application resets (E75). TE-BOOT's panel start-up powers the panel up
again. PH9 needs nothing: it is already low.

**Result (unit, RAM run on SOUND5, USB in).** The owner: "seemed good". Log:
- 8.311 s: "power switch off: standby" and "panel supply off (standby)";
- 18.412 s: "power switch on: restarting";
- boot 8, the installed SOUND5: SWRST 0xC000 (the watchdog, as expected) and
  no crash report. The restart marked `alive` clean.

**Release.** `SOUND6.OP1` (package sha256 14c4ccbe…) is SOUND5 plus E73–E76:
standby at switch-off, with the panel's supply off, and a restart at
switch-on. The full checks passed (`check.sh --device`), and it is gated.

## E77: A 64 KB log (2026-12-01)

**Why.** On SOUND5 and again on SOUND6, a minute of playing pushed the boot's
first lines out of the 16 KB ring (the debug "input" lines, about 40 bytes a
key event).

**Change.**
- `JIM_LOG_RING_SIZE` is now 65536, about four times as much: roughly 1,600
  key events, or the 10 s status lines for well over an hour.
- The magic is now "JLG2", so a ring of the old size, left by an earlier
  image in `.persist`, starts afresh instead of being misread.
- `.persist.4crash` moves 48 KB later. That's harmless: the crash record and
  `alive` are validated by their magic words and check.
- `tests/test_log_ring.c` scales with the size.

**Result (unit, RAM run).** The log started afresh ("boot 1"), and a read
takes a fraction of a second.

## E78: A frame clock (M3.13) (2026-12-01)

**Why.** Every change presented at once. A full present costs 8 ms (13 ms
while playing, E68), so a fast encoder turn or a burst of keys redrew once
per event.

**Change.**
- `jim_os_tick` presents at most once every 33 ms (30 frames a second).
  Changes in between wait and are drawn together.
- `jim_os_pending()`: a change is waiting for the frame. Before it reads
  the screen (`expect ui`, `expect screen`, `screenshot`, `ui`), the
  simulator lets the clock run until the frame is drawn, as the unit shows it
  within a frame. That's at most 33 ms, and only when something is pending.

**Result.**
- Every session passes with its goldens unchanged.
- On the unit (RAM run), turns and a mode change injected over USB were
  drawn correctly.
- `check.sh --device` passes.

## E79: The accelerometer (M3.16) (2026-12-01)

**Evidence.** E52's bus capture shows the stock firmware at 0x53:
- BW_RATE (0x2C) = 0x0A;
- DATA_FORMAT (0x31) = 0x04;
- POWER_CTL (0x2D) = 0x03, then 0x0B;
- then reads of 6 bytes from 0x32.

That is an ADXL345-class accelerometer (inferred from its registers): 100 Hz,
±2 g, left-justified, measuring. It isn't a power device, and the values were
seen on the bus, so S4 allows them with that citation.

**Change.**
- The four writes are on the allowlist (E52) and replayed in the stock
  order at start-up.
- Reads of X, Y and Z: two bytes each, from 0x32, 0x34 and 0x36. The driver
  takes at most 2 bytes a read; the stock firmware reads all 6 in one.
- `accel.c` reads every 100 ms and logs milli-g every 10 s (10 bits, 3.9 mg
  each). `jim_accel_last()` is there for later use.

**Result (unit, RAM run, lying flat).** "measuring", then x −19, y −11,
z 1006 mg, and z 1002 mg 20 s later: 1 g down, steady.

## E80: Sound in, the foundation (M3.15) (2026-12-01)

**Scope** (the owner's call, 2026-12-01). The input path is foundation. Its
meter, gain and monitoring belong to M4's Input module. A first try that
drew a meter in the core's status line was taken back out; it's kept in
`local/patches`.

**Change.**
- **Codec.** R4 = 0x014, the stock firmware's value while the mic was in use
  (E52): the mic goes to the ADC, the DAC to the outputs, and bypass and
  sidetone are off, so nothing from the input reaches the outputs. The ADC
  and mic were already powered (R6 = 0x000).
- **SPORT0 receive**, as the stock application sets it (RCR1 0x4401, RCR2
  0x021F), on DMA channel 3 (its default map, 0x3000). It fills a ring in L1
  like the transmit one: two halves of 128 stereo frames, autobuffer, no
  interrupt. It starts just before transmit.
- **Each audio interrupt**:
  - takes the half the receive DMA isn't writing;
  - splits it into left and right Q31 blocks in L1 bank B;
  - keeps the peak;
  - hands the blocks to the core with `jim_os_audio_in()` before
    `jim_os_audio()`.

  The core keeps them for that block (`jim_os_audio_input()`), the path M4's
  input modules will read. Nothing in the core uses them yet.
- **The 10 s audio line** adds `in PEAK/LATE @PHASE`: the input's peak
  (Q15), the blocks read too close to the receive DMA, and where it was.

**Results (unit, RAM runs).**
- **First try:** reading the same-numbered half was late in 3448 blocks of
  3448, so receive runs behind transmit.
- **Fixed by** reading whichever half receive isn't writing. Receive sits at
  word 247 of 256 at every block: steady, about 100 µs before it crosses into
  the half being read, and the copy takes a few µs. Late 0 after that.
- **The mic, quiet room:** peaks 0x0011–0x0096 (−65 to −47 dBFS).
- **Output unaffected:** late 0, and the audio interrupt's load went from 8
  to 9 per mille.
- **Not tested:** a note played over USB didn't reach the mic, probably
  because the volume knob was down (the gain comes after the output peak).
  The owner talking into it is still to do.

## E81: Line in, selectable (M3.19) (2026-12-01)

**Change.**
- `jim_op1_codec_line_in()` writes the stock firmware's line-input values
  from the bus capture (E52), allowlisted with that citation:
  - R0 = 0x100 (both channels, unmuted);
  - R1 = 0x117 (both channels, 0 dB, unmuted);
  - R4 = 0x010 (the line input to the ADC; bypass and sidetone off).
- `jim_op1_codec_mic_in()` goes back to the mic (R4 0x014, E80).
- `jim_hal_sound_in_select(JIM_SOUND_IN_MIC | JIM_SOUND_IN_LINE)` is the
  choice M4's Input module will make. The simulator has no input, so it
  returns −1 there.
- JimOS starts on the mic.

**Result (unit).** A throwaway RAM-run build, not committed, selected line
and then mic at start-up: "input: line", "input: mic", every write
acknowledged.

**Not tested:** sound through the line input. That needs a cable in the jack.
The guide calls the jack "audio in / mic", and whether the stock firmware
switches to line in by itself when something is plugged in is unknown.

## E82: The real-time clock, read (M3.20) (2026-12-01)

**Change (reads only).** `rtc.c` logs RTC_STAT (0xFFC00300) and RTC_PREN
(0xFFC00314) at start, then once a minute. The field layout is the one
op1emu models (`src/cpu/rtc.cpp`): days in bits 31–17, hours 16–12, minutes
11–6, seconds 5–0.

**Result (unit, RAM run, 2026-12-02 02:11 UTC).**
- "day 7103 09:21:22, prescaler on", then 09:22:22 exactly 60 s later. The
  clock runs at the right rate.
- Day 7103 isn't today under any usual epoch: counting from 2007-01-01 gives
  2026-06-13, from 2000-01-01 2019-06-13. And 09:21 matches no local or UTC
  time now.

So the stock firmware counts from an epoch of its own, or the clock was last
set long ago. A count that large suggests the RTC keeps running across
power-offs, on its own supply. Next: read the stock firmware's clock tool
(shift + help, then tools) statically for its epoch, then put the date in the
log. JimOS doesn't set the clock.

## E83: The LTC2941 data sheet, and a low-battery standby (M3.10b, M3.21) (2026-12-01)

**The data sheet** (`local/datasheets/adi/LTC2941.pdf`, Rev. C, saved by the
owner) against E66–E67's assumptions:
- **Control 0xE0**, the stock firmware's value:
  - B[7:6] = 11: the VBAT alert at 3.0 V;
  - B[5:3] = 100: prescaler M = 2⁴ = 16 (E67's formula ✓);
  - B[2:1] = 00: the AL/CC pin off;
  - B[0] = 0: running.
- **Charge LSB** = 0.085 mAh × (50 mΩ / R_sense) × M/128 ✓. R_sense = 50 mΩ
  is still an assumption, since it's on the board. The guide confirms the
  1800 mAh battery.
- **Status A:**
  - A[7] = 1 means it's an LTC2941 (the 0x80 we read);
  - A[5] counts at the top or bottom: the count **saturates** at 0xFFFF and
    0x0000, it doesn't roll over;
  - A[1] is the VBAT alert: the voltage at SENSE− fell below the threshold,
    watched continuously;
  - every bit but A[7] clears on read once its condition has gone.
- **The count at power-up** is mid-scale, 0x7FFF. The host is expected to
  set it when it knows the battery's state.

**Change.**
- `gauge.c` treats the battery as low once A[1] is set in two reads in a
  row, 8 s apart, while the count isn't rising. It latches.
  `jim_hal_battery_low()`.
- **The core:** when the battery goes low, a "battery low" page (no
  screensaver over it), then standby 10 s later ("battery low: standby").
  `jim_os_standby()` tells the platform.
- **The platform:** any standby now turns the panel's supply off (E76, the
  approved action, now for either cause). A low-battery standby restarts
  once the count rises (charging), or at switch-on (E76).
- **Simulator:** `battery PERCENT low`; `tests/ui/battery_low.jss` with its
  golden, looked at.

**Result.** Simulator: page, standby, silence. Unit (RAM run): it runs
normally, status 0x80, no alert. The low path itself is untested on the unit:
that needs a battery close to empty.

## E84: The LEDs mapped, and the RTC's epoch (static reading and E52's capture) (M3.18, M3.20) (2026-12-01)

A static read of the stock application's code, with nothing copied, checked
against E52's bus capture (`local/captures/bustap-20261201.txt`).

**The LEDs.**
- **Where:** expander 0x27 is an MCP23008. The stock code only ever uses its
  IODIR (0x00), GPPU (0x06), GPIO (0x09) and OLAT (0x0A).
- **Set-up** (0x19AE444): OLAT = 0x00, IODIR = 0xDF, then GPPU = 0xC0.
- **Which pins:** the five LEDs are GP0 (the bottom of the bar) to GP4.
  - An LED lights when its pin is an output: OLAT holds it at 0, so the pin
    sinks the LED's current.
  - Off is an input (high impedance).
  - IODIR's bits 7–5 are kept: GP5 is the codec's line (E44); GP6 and GP7 are
    inputs.
- **Values:** 0xDF none, 0xDE one, 0xDC two, 0xD8 three, 0xD0 four, 0xC0
  five.
- **The two setters** compare against a cached value and skip the write when
  nothing changed:
  - 0x1A88028 sets a count; the assert string names "vu.cpp", "lit_led_count
    >= 0 && <= 5";
  - 0x1A88090 sets a mask.
- **The capture confirms it:**
  - IODIR writes 0xD8 ×110, 0xD0 ×88, 0xDC ×65, 0xDE ×32, 0xC0 ×31 and 0xDF
    ×14, on change only, on a tick of about 29 ms. Each burst ends with
    0xDF.
  - GPIO reads give 1 on the input bits, pulled up through the LEDs.
  - There's no PWM: the LEDs are only ever on or off.
- **What the stock firmware shows:**
  - **VU meter** (L1, partly scrambled; medium confidence): above 0.9 of
    full scale, all five; otherwise (level >> 13) + 1, linear in 0x2000
    steps.
  - **Battery** (0x19B3A0C, inferred): from the power driver's values; below
    a threshold it blinks LED 1.
  - **Standby** (E75):
    - not charging: a fill ramp of about 160 ms a step, then off;
    - charging: one LED chasing upwards, about 600 ms a step.
- **Safety:** 0x27 isn't a power device under S4, and every value was seen on
  the bus, so S4 allows them with that citation. Still, no writes until the
  owner says go (asked, 2026-12-01).

**The RTC's epoch is 2010-01-01** (read directly).
- 0x1AA2A98 reads RTC_STAT. 0x1AA29F4 turns it into a date: days since the
  epoch held at 0x18C2678. The C library's default is 1970-01-01; TE's
  wrappers (0x1A32550 and two more) set it to 2010-01-01, right after the
  RTC set-up, which writes RTC_PREN = 1.
- So the unit's day 7103 is 2029-06-13 to the stock firmware. Today would be
  day 6179: the clock was never set to the real date.
- The "%04d-%02d-%02d %02d:%02d:%02d" format string looks like SQLite's
  date functions (inferred). No clock UI was found in this reading.
- `rtc.c` now logs that date as well. Checked on the unit: "day 7103
  09:28:14, prescaler on (the stock firmware's date: 2029-06-13)". The
  day-to-date arithmetic was checked on the host: day 0 → 2010-01-01, day
  6179 → 2026-12-02.

**Release.** `SOUND7.OP1` (package sha256 864f2990…) is SOUND6 plus E77–E84:
- the 64 KB log;
- the frame clock;
- the accelerometer;
- sound in (the mic) and line in, selectable;
- the RTC in the log;
- the low-battery standby.

The full checks passed (`check.sh --device`), and it is gated. Not installed
yet.

## E85: The LED strip as a VU meter (M3.18) (2026-12-01)

**The owner's go-ahead** (2026-12-01): LEDs yes, as a VU meter for now. A
charging animation in standby (screensaver-like) and the battery's capacity
in the help screen come later.

**Change.**
- `leds.c` writes expander 0x27's IODIR: 0xDF none lit, up to 0xC0 all five
  (E84). Every value was seen on the bus (E52), and they're allowlisted with
  that citation.
- Writes happen on change only, on a 30 ms tick like the stock firmware's,
  and stop after a failed write.
- The strip goes dark at standby.

**Tuning with the owner, on the unit:**
1. **The stock firmware's scale** (linear, on the level after the volume):
   "a bit of activity", but volume fully up didn't reach the top. The owner:
   measure the digital level in dBFS, not what the speaker plays.
2. **Now the mix before the volume knob, on a dB scale:** one LED each at
   −40, −30, −20, −12 and −6 dBFS. It was flickery on a held note: the peak
   crossed a threshold back and forth.
3. **Meter ballistics:**
   - it still rises at once;
   - it holds 300 ms;
   - then it falls one LED every 100 ms;
   - an LED only goes out once the level is 2 dB under its threshold.

   The owner: "Great! sounds good".

**The mic, from the same session** (the 10 s audio lines):
- quiet: 0x000F–0x0039 (about −66 to −55 dBFS);
- **the owner talking: 0x0BBF (about −21 dBFS)**;
- while playing: 0x023A–0x026D (about −34 dBFS), the speaker picked up.

Sound in (E80) works.

## E86: The tape's first steps on the unit (M4.7, tape.md T1–T2) (2026-12-01)

**The platform** (T1, the gaps the tape found):
- **Slots:** synth and tape, each with its event queue. The audio chain runs
  synth → tape (its input is what is heard) → out. Each mode shows its slot's
  module.
- **The module ABI gains:**
  - `JIM_MODULE_TAPE`;
  - key events for the keys a module asks for (`keys`, `JIM_EVENT_KEY` with
    the shift state);
  - endless parameters (`endless`, `JIM_EVENT_TURN` with the detents);
  - big memory (`bulk_size`; `config.bulk`, `bulk_bytes`).
- **On the unit, the big memory** is 31 MB of SDRAM at 0x00100000 (`.bulk`,
  NOLOAD). It is cleared by memory DMA at start, since the core's own SDRAM
  writes starve the video (E40).
- Modules may include the UI kit to draw (`tools/check_layers.py`).

**The tape** (T2, `modules/tape`):
- eight mono 16-bit tracks, one velocity (white's speed and blue's push,
  which decays);
- interpolated playback, and overdub recording at every sample the head
  crosses;
- T1–T4 (shift for 5–8), record + play, stop, stop + left/right;
- its own screen: eight lanes along the top, head in the middle.

Simulator: `tests/ui/tape.jss` records the synth, goes back and plays it
(golden looked at).

**Result (unit, RAM run, driven over USB).**
- Recorded 2.1 s of a held c4 on track 1, and the lane showed it.
- Stop + left, then play: the output's peak was 0x0348FFFF with the synth
  silent, so the tape played back.
- `ppi` stayed at 0800 (no underrun); audio late 0.
- **Costs:**
  - The audio interrupt's load went from about 1% to 13% mean (17% worst):
    eight tracks read from uncached SDRAM, interpolated, every frame.
  - The tape screen takes 17.5 ms a present (the shell's: 8 ms). The lane
    loop walks the map for every pixel. T9's job.

**The limits found.**
- L1 code holds 47.2 of 48 KB again; L1 data bank A 16.2 of 16 KB (the
  tape's state had to shrink its map to 256 blocks a track).
- More tape (T3–T9) needs the instruction cache and code in SDRAM first
  (M4.5's prerequisite, now urgent).

## E87: Drawing fast enough for a moving tape (M4.7) (2026-12-01)

**The owner, on E86's tape:** "very unresponsive and janky, it should be
buttery smooth". Two causes:
- The tape's screen only redrew on input, so while the tape rolled the head
  and time froze, then jumped.
- Drawing was slow: 15.4 ms a present. The main loop, which also polls the
  keys, stalls for that long.

**Measured** (the 10 s line now gives a present and its drawing share,
`draw N (scene M) us`):
- **Before:** a present 15.4 ms, 13.0 of it drawing the scene; copying the
  tiles was only 2.3 ms.
- **The cause:** on the unit the scene is drawn once per 32 × 32 tile, 50
  times a frame, and most of each pass lands outside the tile.

**Changes.**
- `jim_text` skips characters (and whole lines) that can't touch the canvas.
- On the unit the UI kit doesn't record what it draws
  (`jim_ui_set_recording(0)`): nothing there reads the record, and it was a
  string copy per widget per tile.
- The tape's lanes are drawn only in the tiles they cross, and step the map
  without a division a column (the Blackfin has no divider).
- The tape's screen code is compiled for size (L1 code is full). The
  pin-watch image is built only on request (E73's job is done; it no longer
  fits).
- `animating`, an optional module callback: nonzero while its screen moves
  by itself. The host redraws it every frame (at most 30 a second, E78's
  frame clock). The tape animates while it rolls or the push dies away.

**Result (unit, RAM runs).**

| Screen | Before | After |
|---|---|---|
| shell (synth) | 8.2 ms (drawing 6.3) | 4.9 ms (3.3) |
| tape | 12.3 ms (drawing 9.9) | 4.6 ms (2.7) |
| tape, rolling and recording, every frame | not redrawn | 5.3 ms at most; late 0, `ppi` 0800 |

**Also:** the disk filled. 308 gate runs kept three NAND images each (about
1.6 GB a run). Their images were removed (the records, traces and screens
stay), and the gate now deletes them itself once the record is written.

## E88: The other half of L1 (2026-12-01)

**Question.** L1 was full (code 47.7 of 48 KB, data bank A 16.2 of 16 KB).
The plan was the instruction cache and cold code in SDRAM. But the BF52x has
more L1 than JimOS used. Each of its three banks has a second half that is
either SRAM or cache:
- the instruction bank's 16 KB at `0xFFA10000`;
- data bank A's 16 KB at `0xFF804000`;
- data bank B's 16 KB at `0xFF904000`.

Which is it on the unit, as JimOS runs?

**Evidence first.**
- TE-BOOT's menu path turns the instruction cache on (op1emu trace:
  `IMEM_CONTROL` 0x6, with CPLBs). Its INIT, which runs before the boot ROM
  loads the application, loads its own code to `0xFFA10000` and data to
  `0xFF804000`, so they are SRAM then.
- The stock application loads data into `0xFF904000`–`0xFF907E00`.

**Measured (unit, a RAM run, reads only):** `l1: imem 00000001 dmem
00001001`. Both caches are off, so all three halves are SRAM.

**Change.**
- `op1.ld`: a second code section, `.text_c`, at `0xFFA10000`, holding the
  shell (`libjim_os`) and the UI kit. Both banks run at full speed.
- The core's state (`.sdram_bss`, 7 KB) moved to data bank A's second half.
- Bank B's second half is open for buffers (`.l1b_hi`).
- Nothing is loaded into the data halves, only zeroed by `crt0` or filled by
  its owner, so the boot ROM never writes them. Code at `0xFFA10000` is
  loaded, as TE-BOOT's INIT is.
- The boot log line `l1: imem … dmem …` stays: if a future boot path left a
  cache on, the log would say why the image fails.

**Result (unit, RAM run 19).** It starts and plays normally: late 0, `ppi`
0800. L1 code is 35.1 of 48 KB plus 11.8 of 16 KB, and data bank A is 9.0 of
16 KB plus 7.1 of 16 KB. There is no new SDRAM traffic, which a cache would
have added. The cache stays available for later: modules pushed into RAM
could run from SDRAM through it, at the cost of this 16 KB of SRAM.

## E89: Strips, copies only of what changed, and frame pacing (2026-12-01)

**Why.** After E87, drawing was still the larger part of a present: 3.3 of
4.9 ms on the shell. The scene was walked once per 32 × 32 tile, 50 times a
frame, and that walk, not the pixels, was most of the cost. Every tile was
also copied every time, changed or not.

**Changes.**
- **Strips.** The unit draws the screen in strips, the screen's width and 20
  rows, in data bank B's free half (E88; 16,000 bytes, wide enough for
  op1emu's 400 × 200 panel). That is 8 walks of the scene a frame instead of
  50.
- **Copies only of what changed.** Each 32-wide block of a strip gets a
  checksum (rotate and add, a word at a time). It is copied by memory DMA
  only if the checksum differs from the one at its last copy. A failed copy
  forgets its checksum, so the next present copies it again.
- **Frame pacing.**
  - `jim_hal_present` and `jim_hal_present_area` return how long they took,
    in µs (the simulator returns 0, or what `draw-cost US` sets).
  - The shell's frame clock stretches so drawing takes at most a quarter of
    the main loop's time: from 33 ms up to at most 100 ms.
  - On the unit a present's time includes the audio interrupts that preempt
    it, so a heavy audio load slows the frames first.
  - It logs when frames slow and when they're back at full rate. Session
    test: `tests/ui/pacing.jss`.
- The 10 s audio line now gives the blocks the slowest present copied:
  `draw N (scene M us, B blocks)`.

**Result (unit, RAM runs).**

| Screen | E87 | E89 |
|---|---|---|
| first frame (all 80 blocks copied) | 4.9 ms (drawing 3.3) | 3.5 ms (drawing 0.84) |
| tape rolling, every frame | 5.3 ms | 2.2 ms (drawing 1.6), 3 blocks copied |
| idle shell with the 1 s battery redraw | 4.9 ms | under 1 ms, 0–14 blocks |
| 16 notes held, encoders turning (audio 38%) | n/a | 2.7 ms; late 0, `ppi` 0800; frames stay at 30 |

A whole-screen copy now costs more than E87's (32 × 20 blocks are 80 DMA
transfers instead of 50), but a frame rarely changes everything. The
screens (synth, settings, tape) look right on the unit, with nothing stale.

## E90: The whole tape (M4.7, tape.md T3–T10) (2026-12-02)

**What was built** (tape.md, "How it is built"):
- **Speed and direction.** Varispeed, fixed steps, reverse, rewind and fast forward.
- **The scrub and rec arm**, by hand.
- **Loops and bars.** Loop points, the loop toggle, moving the loop.
- **Takes.** Lift, drop, split, join, slide, all-tracks lift, the loop region lift.
- **Tricks.** Break, reverse, chop and the memos.
- **Input and erase.** Bounce (out to in), erase, and the core's mic key (input monitoring, mic or line).
- **The full screen.** Lanes on top, small turning reels, takes coloured by track and head, the loop, and bar
  ticks.

The audio lives in a pool and tracks are segment tables, so every edit is a
change to a few table entries, safe in the audio interrupt.

**Bugs found on the way.**
- **Recording was a frame late.** It wrote at the sample after the head (and
  the first sample twice). Now the input goes to the sample under the head,
  and to every sample the head crosses before the next frame.
- **Levels at the top lost an LSB.** Out and record levels at their top now
  pass the signal at exactly unity.
- **Stale screens (core).** When a key or a turn reached a module, the
  screen could be redrawn before the audio path had handled the event, and
  then showed the old state until something else redrew. That was part of
  E87's "unresponsive". The shell now remembers where its last event to a
  module sits in the queue, and redraws once the audio path has passed it;
  `jim_os_pending` counts it.
- **Lift with a loop set but off** cut the loop's region. Now that happens
  only while the loop is on.

**Tests.**
- `tests/test_tape.c`, eight cases on both the host and Blackfin:
  - what is recorded plays back sample for sample, forwards and recorded
    backwards (reversed);
  - overdub adds;
  - rec arm by hand;
  - split, lift, drop, join, slide and erase;
  - a loop overdubbed three times stays one take;
  - the loop region lift;
  - the all-tracks lift and drop.
- `tests/ui/tape_features.jss` drives every feature through the shell's
  keys.

**Code space.** At -O3 the tape was 15 KB and L1 code overflowed.
- The tape is now compiled for size on the unit, but for `process` (-O2).
  That makes it 12 KB.
- The shell is compiled for size too: `jim_dsp` now provides
  `__umulsi3_highpart`, which -Os divisions by constants call and this
  libgcc lacks.
- L1 code: 45.0 of 48 KB, and 11.6 of 16 KB in the second bank (E88). The
  next large module needs the instruction cache, or code in SDRAM.

**Result (unit, RAM run).**

| | Audio CPU (mean/worst, ‰) | Late | `ppi` | Present (worst) |
|---|---|---|---|---|
| idle, empty tape (E87: 120) | 82/84 | 0 | 0800 | n/a |
| recording the synth, track by track | 136–229 / up to 264 | 0 | 0800 | 3.7 ms |
| 8 tracks playing, looped, synth idle | 216–219 / 233 | 0 | 0800 | 3.6 ms |

Eight tracks read from uncached SDRAM, two samples each a frame, didn't
make the video underrun. The screen showed the eight takes, the loop and the
head as in the simulator.

**Follow-up (2026-12-02).**
- **A stopped tape was a held sample.** Playback read the sample under the head
  even with the tape stopped: a DC offset, and a click on every stop.
- **Fix.** The tape's sound now follows its motion, as a head's does: full
  from a quarter of normal speed, fading towards nothing as the tape stops,
  smoothed per call. Stopping fades, starting comes up in about 20 ms, slow
  scrubs and break's spin-down get quieter, and a stopped tape is silent
  (`test_stopped_is_silent`).
- **The record level defaults to unity:** what is heard is recorded.
- **The Blackfin simulator suite passes** with `test_tape`. On the unit
  (RAM run) recording and playback run with late 0 and `ppi` 0800.

**Second follow-up (2026-12-02): a weighted scrub.** The owner, from the
unit: the scrub should be "more dramatic and weighted", a fast spin moving
about 3 s and ramping down with inertia. Before, a detent added 0.09 of normal
speed and the push lost 1/16 a call (gone in tens of milliseconds, a step that
depended on the block size). Now each detent adds about 0.27 (up to 12 times
normal), and the push slows by drag (a time constant of 2^16 frames, about
1.4 s) plus a constant friction, both per frame moved. A model of the sums
picked the numbers: 20 detents in 160 ms carry the tape about 3.1 s and stop
in about 1.5 s; six slow detents about 0.3 s; one detent about 16 ms.
`test_scrub_flywheel` checks a fast spin travels 2.5–3.6 s, slows each
stretch, and comes to rest.

## E91: A fast flick of an encoder was lost (2026-12-02)

**The report.** The owner, from the unit, after the weighted scrub: "if you
do a fast short flick it doesn't do anything".

**The cause.** 0x22 (the encoders) was read every 5 ms from the main loop,
which drawing can hold up for a few more. Each read is about 0.6 ms of
blocking I2C at 75 kHz. A fast flick crosses a quarter of a quadrature cycle
every couple of milliseconds. Three quarters forward between two reads look
like one quarter back, so the flick counted backwards and cancelled itself.
The USB-injected turns of the earlier test (E90's follow-up) bypass the
decoder, so they hid this.

**The fix.**
- **The decoder** (`keys_decode.c`): while the encoder spins fast (its last
  step was two quarters or more), a step that looks like one quarter back
  counts as three forward. Slow wobbles decode as before.
  `test_keys_decode` covers a flick read at 2, 3, 2 and 1 quarters a read,
  then a slow wobble.
- **Reads more often:** every 4 ms at rest, every 2 ms for half a second
  after an encoder moved.
- **Reads during drawing:** between the strips of a screen being drawn
  (`jim_keys_sample`, which only keeps the detents; `jim_keys_poll` sends
  them). The read time isn't counted as drawing, so frame pacing doesn't see
  it.
- **The log:** every 10 s in which an encoder turned, it says how far apart
  the reads were at most, and how many fast steps there were.

**On the unit (RAM run).** Idle audio is unchanged: cpu 82/84 permille, late
0, ppi 0800. The only gap logged so far is a 494 ms stall at boot. The flick
itself needs the owner's hand: a fast flick of blue should now move the tape,
and the log line shows the read gaps.

**The owner's flicks (2026-12-02).** "Looks good". The log while flicking
said `fast steps` 5–41 in each 10 s, so the new decoding rule was doing the
work. Reads were at most 7.4–9.2 ms apart, not the 2 ms aimed at: something
else holds up the main loop that long. The suspects are the other I2C
polls (gauge, accelerometer, clock, volume, key scans) and a frame's drawing.
Worth finding before relying on faster reads.

## E92: What holds up the main loop (2026-12-02)

**The question.** The owner asked whether the battery, the accelerometer and
the clock need reading all the time, or only when a module asks. E91 had
found encoder reads up to 9 ms apart.

**The measurement.** A new log line every 10 s gives the longest key poll,
sensor poll and tick (drawing) of that window. Each I2C read blocks the main
loop for 0.6–0.75 ms at 75 kHz. The audio isn't affected: it runs in its
interrupt.

| Main-loop step | Before | After |
|---|---|---|
| keys: the 100 ms safety-net scan read the panel expander and all four key expanders at once | 4.5 ms every window | 1.4 ms |
| sensors: the volume knob (about 2 ms a read, likely the chip holding the bus), gauge, clock, accelerometer | 2.0 ms, 3.8–5.0 with the accelerometer | 2.0 ms, 2.6 with the gauge |
| tick (drawing; the encoders are sampled between strips, E91) | 2.9–3.5 ms | about the same |

**What changed.**
- **Accelerometer:** read every 100 ms only while something asks
  (`jim_accel_last`, kept on for a second). Nothing does yet, so now it's read
  every 10 s for the log. Before, it was three reads every 100 ms for no one.
- **Battery gauge:** stays polled (every 8 s, as stock). The low-battery
  shutdown depends on it whatever module runs, and it costs nothing.
- **Clock:** stays polled (every 60 s), which also costs nothing.
- **Key scan:** the panel expander (the power switch) and each key expander
  are still read once every 100 ms, but one at a time, 20 ms apart.
- **Volume knob:** read every 60 ms at rest, and every 20 ms for a second
  after it moves.

**Next.** The real fix is interrupt-driven I2C (M3.7): the bus moves bytes
while the CPU draws, and none of these reads blocks.

## E93: The unit's claim, for parallel agents (2026-12-02)

**Why.** The owner wants several agents working at once. There is one unit,
and a RAM run, `jimos do` or `jimos log` from two agents would collide.

**What.**
- **The claim** (`tools/device_lock.py`): every use of the unit
  (`op1_usb.Device`, so `jimos run/do/log/screenshot/crash` and the restart
  request) takes or renews it. While another holder has it, the use is
  refused. Claims expire after 15 minutes without use. There are also
  `jimos device status|claim|release`.
- **Worktrees:** `scripts/worktree.sh` makes a worktree per agent, linked to
  the main checkout's toolchain and `local/`.
- **The rules:** `docs/parallel.md` has the lanes, file owners and phases.

`tools/test_device_lock.py` runs in `check.sh` and covers:
- take, renew and refuse;
- an expired claim is free;
- release and `--force`;
- an unreadable claim file counts as free.

**On the unit.**
- **Free:** `jimos log` took the claim as `jimos`.
- **Held by another agent:** with `JIMOS_AGENT=drums`, `jimos do`,
  `jimos run` (before building) and `op1_usb.py --pins` were refused, naming
  the holder, the note and the time left.
- **A trial worktree (`jimos-trial`):**
  - `git status` was clean (its links are ignored);
  - `check.sh` passed (host and Blackfin builds through the linked
    toolchain);
  - it was refused the unit by name.

**A fix on the way.** `.gitignore`'s `/local/` matched only a directory, so a
worktree's `local` *symlink* would have been committable (TE material,
SAFETY.md S6). Patterns without the slash now cover the links, and
`worktree.sh` checks git ignores them.

**Follow-up (2026-12-02): invisible when working alone, compared with labs.**
The owner asked whether this is how shared-device work is usually done, and
that a single developer shouldn't notice it. labgrid, LAVA and Jenkins'
Lockable Resources put a lock or queue in front of each board, as here
(docs/parallel.md has the comparison).

Fixes, so it stays out of a lone developer's way:
- **Windows:** `fcntl` doesn't exist there, so every device command would
  have failed. It now locks with `msvcrt`.
- **An unwritable lock directory** now warns and goes ahead.

Added, from those tools:
- **Waiting:** `jimos device claim --wait MINUTES`.
- **What the unit runs:** recorded by `jimos run` (image, checkout, commit,
  whether there were uncommitted changes, time). `jimos device status` shows
  it, even after the claim ends.

Tested in `test_device_lock.py` and on the unit: a run recorded `jimos-os.ldr
from jimos at 623e35e with changes`. The Windows path is untested, as there
is no Windows machine here.

## E94: The drive, the first effect module (M4.3) (2026-12-02)

**The question.** Phase 2 of docs/parallel.md is one module per lane, written
only against `jim/module.h`. Does the module ABI (v2, ADR 0007) carry an
effect as well as it carries a synth? M4's goal table asks for "a simple delay
or drive", proving one ABI for a synth's effect slot and the master rack.

**The module.** `modules/drive` (`org.jimos.drive`, kind
`JIM_MODULE_EFFECT`), per channel:

| Stage | What | Why |
|---|---|---|
| gain | 1x to 64x (+36 dB), cubic on the encoder | a quiet signal is gained by exactly this |
| clipper | `1.5g - 0.5g^3` on g saturated to [-1, 1] | smooth knee, flat at full scale, odd |
| DC blocker | one-pole highpass at 6.9 Hz | a lopsided wave (sub's pulse) clips more on one side: DC was -29 dB at full drive, now -45 to -69 |
| tone | one-pole lowpass, about 1 kHz to open | |
| mix, level | dry to wet; silent to unity | |

Encoders: blue drive, green tone, white mix, orange level; no shift layer, no
taps. All four glide per sample (time constant 128 samples), so the output
doesn't zipper and doesn't depend on the host's block size. It isn't
oversampled, so it aliases at high drive: an oversampled shaper is for a later
module.

**Defaults.** Drive about 5x (+14 dB), level 9000 (-11 dB). The sub chords
come out within 1-2 dB RMS of the dry render, peaking at -11.2 dBFS (the
level). At first the level was 16000, which made them 6-7 dB louder: too hot
for an effect that is on from the start.

**Tests** (`tests/test_drive.c`, host and Blackfin simulator):
- **The golden hash** (`0x181090f2`): the sub engine's chords through the
  drive, in place, with each control moved at frames no block size aligns
  to. It is identical in blocks of 1, 7, 32 and 64 frames, and on the Mac
  and the Blackfin.
- **Behaviour:**
  - no input is exact silence;
  - in place is bit-identical to separate buffers;
  - never louder than the level, and reaches it;
  - more drive is louder but squashed (64x the gain is under 48x louder);
  - drive 0 is clean (within 4%, the DC blocker's 1.8 degrees at 220 Hz);
  - mix 0 is dry;
  - a dark tone slows the edges 4.9x;
  - no DC from a symmetric input.

A test found one mistake on the way: the clipper's slope at zero is 1.5, so
"drive 0" was 3.5 dB hot until the 2/3 went into the gain.

**Cost** (`bench/bench_effect.c`, simulator estimate, one 32-frame stereo
block in place). The cost is the same at every setting: no branches on the
controls.

| Version | Cycles a stereo frame | Of the audio budget |
|---|---|---|
| first: `q31_mul_q15` (two 32-bit multiplies each, no fast path), helpers not inlined | 524.6 | 5.7% |
| `q31_mul_q31` on the Q31 glides (three single-cycle 16x16 multiplies), inlined, mix as `dry + mix (wet - dry)` | 256.8 | 2.8% |
| each channel in its own pass (both at once spilled the eight data registers) | 249.1 | 2.7% |
| the clipper's cube in Q15 (its rounding is about -100 dB at the output) | **227.1** | **2.5%** |

That is about 1.5 sub voices. Code: 1.3 KB (the Blackfin build, -O3). A lesson for every module
lane: on the Blackfin, `q31_mul_q15` costs several times what `q31_mul_q31`
does. Keep controls as Q31 and multiply with that.

**Not done: the Core lane's part of M4.3.** The shell has no effect slot yet,
so the drive isn't heard in the simulator or on the unit. The host's side
(M4.2's chain: a synth's effect slot and the master rack) belongs to the Core
lane, and the drive needs nothing from the ABI that isn't in v2. When the slot
exists:
- a `tests/ui/drive.jss` session: its bars, its help;
- a device check for Platform: `jimos do "press synth; turn enc1 20"` with the
  drive in sub's slot. Expect the bars to move, the sound to drive, and
  `late 0` in the log;
- the per-module CPU meters (M4.4) check the 2.5% on the unit. The simulator
  matched compiled L1 code within 1% in E11.
- the drive isn't linked into the OS image yet, so it takes no L1 today. Its
  1.3 KB of code needs room agreed with Platform when it is (L1 code holds
  45.0 of 48 KB: parallel.md, "Budgets").

**Release (2026-12-02).** `SOUND8.OP1` (package sha256 483a17d1…) is `main` at
45b2dc1. It is the first release since SOUND7 and adds:
- the whole tape (E90): eight tracks, every guide feature, the weighted
  scrub;
- strip drawing and frame pacing (E89);
- the L1 halves (E88);
- fast encoder flicks (E91);
- the main loop's stalls cut (E92).

It has no cache code (E95 isn't done). The drive module (E94) is built but
not in the image.

The full checks passed (`check.sh --device`), and it is gated: a worktree
build of the same commit gave the same package hash.

## E95: The instruction cache and code in SDRAM (2026-12-02, platform lane)

**Why.** L1 code held 45.0 of 48 KB plus 11.6 of 16 KB (E88, E90): the next
module wouldn't fit. Code off the audio path should live in SDRAM and run
through the instruction cache, as the stock application's does (`IMEM_CONTROL`
0x7, E11).

**Evidence first.**
- **TE-BOOT's own CPLB map** (its menu path, the op1emu trace):
  - every entry invalidated first;
  - L1 code a 1 MB page, `0x20003` (locked, not cacheable);
  - each 4 MB of SDRAM `0x31005` (cacheable);
  - then `IMEM_CONTROL` 0x6.
- **TE-BOOT's LDR:**
  - its second stage runs from SDRAM 0x00000004-0x00029294;
  - its zeroed data is at 0x01000000 and up;
  - it loads and zero-fills all the L1 it uses itself.
- **A `CALL` reaches ±16 MB, wrapping at 32 bits,** so low SDRAM (below
  0x00A00000) is in direct reach of L1. No long calls are needed.

**What was built.**
- **`op1.ld`:** `.text_sdram` at 0x00040000 (768 KB of room) holds:
  - the shell, the UI kit and drawing;
  - the drivers polled from the main loop;
  - anything marked `JIM_COLD` (new in `jim/module.h`: GCC's `cold`, so
    `.text.unlikely`).

  The audio path stays in L1: the audio interrupt, `audio.c`, the modules'
  `process`, the DSP library, libgcc, the crash report, the restart, the
  cache's code and the RAM run. The upper 16 KB of L1 code (0xFFA10000) is
  now the cache, so nothing is loaded there.
- **`cache.c`:** TE-BOOT's 16-entry map, entry for entry, then
  `IMEM_CONTROL` 0x7. The cache is turned off before every restart
  (`restart.c`) and before the RAM run's loader (`ramrun.c`).
- **An integrity check:** `mkldr.py` writes a checksum of `.text_sdram` into
  the image. At start the image checks it and logs `l1: code in SDRAM: N
  bytes, checksum …, intact`.
- **The tape's drawing** is `JIM_COLD`.

**Measured (unit).**
- **L1 code:** 21.9 of 48 KB, with 37.5 KB in SDRAM (was 58 KB, all in L1).
- **The log:** `imem 00000001 -> 00000007`; the SDRAM code intact after RAM
  runs.
- **Same input script, cache off (previous build) / on:**

  | Load | Present max | Main-loop tick max | Audio CPU mean/worst |
  |---|---|---|---|
  | Boot | 3,525 / 3,517 µs | 2,134 / 2,399 µs | 82/84 ‰, both |
  | Tape recording + chord | 3,740 / 3,984 µs | 4,411 / 4,662 µs | 115/134 / 115/135 ‰ |
  | 6 notes + encoders | 4,557 / 4,544 µs | 5,228 / 5,220 µs | 124/188 / 124/182 ‰ |

  Late 0 and `ppi` 0800 throughout: no measurable cost, no video underrun.
  The audio path never left L1.

**The hang path: a black unit.** `jimos-os-hangtest` with the cache on didn't
come back. The screen went black (the display stopped), even with COM held,
so TE-BOOT never reached its menu. Power removed: back, every time (Goal B
held). About 20 runs on the unit followed, each failure costing the owner an
unplug:

1. **A watchdog reset with the cache on (plain reset event):** failed, both
   with our narrow CPLB map and with TE-BOOT's own.
2. **The cache turned off before every reset.** The watchdog's event is now
   an **NMI** (`WDEV` 01, HRM 12-8). Its handler, in L1, turns the cache off
   and restarts through the watchdog's reset, as `jim_op1_restart` does. ADI
   recommends a watchdog reset in the NMI handler (HRM 16-23).
   - **First tries hung in the NMI:** `WDRO` "can be cleared only by writing
     a 1 to the bit when the watchdog has been disabled first" (HRM 12-8),
     and an enabled watchdog with `WDRO` set counts from 0xFFFFFFFF (54 s).
     The handler had disabled and cleared in one write. `arm()` now
     disables, clears, loads and enables in that order, and the RAM-run
     loader clears `WDRO` too.
   - **Fixed:** `jimos-os-nmitest` counted one NMI every 2 s, with the cache
     on, the main loop running and late 0. Its fourth NMI restarts the unit:
     that came back.
3. **Bisection.** It came back every time when the image had its main loop:
   - with groups of the main loop's work left out (audio service; keys and
     sensors; the OS tick);
   - with all three left out;
   - hung but with the main loop *present* (twice).

   It never came back when the compiler had dropped the main loop (code after
   an infinite hang loop), whatever was changed:
   - hung in L1 or in SDRAM;
   - a jump to itself or a loop with work;
   - answering USB, with the panel's video serviced;
   - the code in SDRAM at 0x00800000 rather than 0x00040000;
   - L1 data zeroed before the reset;
   - **the cache never on;**
   - 4 KB of padding.

   The previous build's hang test (no SDRAM code) came back.

**Conclusion.**
- **Unexplained:** why an image laid out without its main loop doesn't
  survive a watchdog reset. The code that runs before the hang is the same
  (the same calls). TE-BOOT initialises all the L1 it uses. The cache isn't
  involved.
- **Every real image passes:** all have a main loop. `jimos-os-hangtest` now
  hangs with its main loop kept (a `volatile` flag), as a real hang would.
- **On the unit, from the final code:**
  - hangtest: back, reported "hung, main loop at 000443F2";
  - nmitest: back;
  - crashtest: back, "misaligned data access at 0004463C";
  - stalltest: back, "the audio stopped for 2 s".
- **These four are now a release check** (first-flash.md). A failure costs a
  power cycle, never TE-BOOT.

**Lessons.**
- The WDRO rule was on page 12-8. Reading the manual first would have saved
  three unplugs. That's why AGENTS.md now has the rule and
  docs/hardware/references.md.
- **Still missing:** the Blackfin Programming Reference (the core: events,
  caches, reset state) and the latest anomaly list, which may explain the
  open question.

**Follow-up (2026-12-02): an anomaly the tests missed.** With the
Programming Reference and the anomaly list now in `local/datasheets`, anomaly
05000475 turned up: "Possible Lockup Condition when Modifying PLL from
External Memory… an infinite stall will occur". E95 had put `clocks.c`
(which sets the PLL as TE-BOOT does) in `.text_sdram`.
- **Why the unit never showed it:** every test was a RAM run, which skips
  the clock set-up. A cold boot of an installed image would have run it from
  SDRAM, though only if TE-BOOT's PLL values differed, which they normally
  don't.
- **Fixed:** `clocks.c` is back in L1, with the anomaly cited in `op1.ld` and
  `clocks.c`.
- **The open question** (an image without its main loop not surviving a
  watchdog reset): nothing in the anomaly list matches it. The Programming
  Reference is still to be read for it.

## E96: The EQ, a six-band effect module (2026-12-02)

**The ask.** The owner, after E94: a six-band EQ effect, orange for dry/wet.
It is the second effect on the module ABI (v2), and the first to use the
shift layer.

**The module.** `modules/eq` (`org.jimos.eq`, kind `JIM_MODULE_EFFECT`).

| Control | Band | Kind |
|---|---|---|
| blue | 100 Hz | low shelf, Q 0.71 |
| green | 250 Hz | bell, Q 1 |
| white | 700 Hz | bell, Q 1 |
| orange | dry/wet | |
| shift + blue | 2 kHz | bell, Q 1 |
| shift + green | 5 kHz | bell, Q 1 |
| shift + white | 10 kHz | high shelf, Q 0.71 |
| shift + orange | unused | |

Each band runs -12 to +12 dB, flat in the middle of the encoder.

**Design.** Each band is a state-variable filter in Simper's trapezoidal form
(as `jim/dsp/svf.h`), with his gain-dependent shelf and bell designs.

- **The simple form failed its test.** The first version added (G - 1) times
  a fixed filter's low-pass, band-pass or high-pass output. Its bells were
  exact at their centres, but its shelves cut only to -7 dB (100 Hz shelf,
  at 30 Hz) and -5 dB (10 kHz, at 16 kHz). Low-pass, k band-pass and
  high-pass sum to the input, so the band-pass term moves a cut shelf's
  transition octaves away from its corner.
- **What fixed it.** The gain-dependent designs (the RBJ cookbook's
  equivalents) make a cut the mirror image of the boost.

Measured at each band's centre (shelves at 30 Hz and 16 kHz):

| Band | +12 dB | -12 dB |
|---|---|---|
| 100 Hz shelf | x3.93 | x0.253 |
| 250 Hz | x4.05 | x0.246 |
| 700 Hz | x4.00 | x0.251 |
| 2 kHz | x3.99 | x0.250 |
| 5 kHz | x3.98 | x0.251 |
| 10 kHz shelf | x3.81 | x0.262 |

The target is x3.98 and x0.251.

**Control rate.** The coefficients depend on the gain, so:
- **Gliding:** gains glide on a 16-frame tick on the absolute frame count,
  so the output is the same in any block size.
- **Redesign:** only a moving band is redesigned (one division).
- **Flat bands:** a band at 0 dB is skipped and its filter cleared.
  Corrections are computed as (m0 - 1) v0 + m1 v1 + m2 v2, which is exactly 0
  at 0 dB, so a flat EQ passes its input bit for bit. A test checks this, and
  the flat render matched the dry render byte for byte.

**Tests** (`tests/test_eq.c`, host and Blackfin simulator):
- **The golden hash** (`0x9787756b`): the sub chords through the EQ with
  bands and the mix moved mid-render. It is identical in blocks of 1, 7, 32
  and 64, and on both targets.
- **The rest:** flat is exact, each band's gain as tabled, a 250 Hz boost
  leaves 5 kHz within 0.5 dB, dry is the input, no input is silence.
- **Simulator time:** 117 s, mostly the golden's two sub renders (the drive's
  test takes 82 s). The device tests run in parallel, so `check.sh --device`
  now takes about 2 minutes.

**Rendered** (sub chords, `audio_stats.py`): no clipping, DC -70 dB or below.
Low -12 dB with high +12 dB moved the opening's centroid from 280 to 331 Hz.
The reverse moved it to 230 Hz.

**Cost** (`bench/bench_effect.c`, simulator estimate; the mean is of settled
blocks, the worst includes the glide's redesigns):

| Version | Cycles a stereo frame |
|---|---|
| the simple form, six filters every sample, interleaved | 1166 (12.8%), flat or not |
| Simper's designs, band by band through a 16-frame buffer, flat bands skipped | flat 92, two bands 473 |
| the low-pass as g v1 (svf.h's a2 ic1 + a3 v3 = g v1: four products, not five), nothing done when all flat | **flat 37.6 (0.4%), two bands 385 (4.2%), all six 966 (10.6%; worst block 12.3% while all six glide)** |

So each moved band costs about 155 cycles a stereo frame (1.7%). That is
about 80 cycles a band, a channel and a sample: four 3-multiply Q31 products,
the saturating SVF updates and the correction. Code: 5.0 KB (-O3).

**Next:**
- Six moved bands are heavy for one effect. A hand-written kernel (both
  channels in the dual MACs) could likely halve it. It must be measured on
  the unit (AGENTS.md: hand kernels ran 18% over the simulator in E11).
- As for the drive (E94): the session, device check and L1 room wait for the
  Core lane's effect slot. For the device check: `jimos do "turn enc1 20"`
  with the EQ in the slot should move the 100 Hz bar, and the log should show
  `late 0`.

## E97: Analog-matched EQ, a shared FFT, the EQ's analyser and ABI 3 (2026-12-02)

**The ask.** The owner wanted a very good utility EQ, "like FabFilter Pro-Q 4", and a spectrum analyser, with the
FFT made generic for other modules.

**What Pro-Q does.** Its help ([processing modes](https://www.fabfilter.com/help/pro-q/using/processingmode)) has
three modes:
- **Zero Latency** matches an analog EQ's magnitude response with no delay.
- **Natural Phase** also tracks the analog phase. Its method is unpublished, and ADR 0005 rules out copying it.
- **Linear Phase** adds 3072–5120 samples (70–116 ms) of delay. FabFilter calls it a tool for specific problems
  rather than a more transparent option.

A delay that long on a synth being played is unusable, so the goal here is Zero Latency's: no cramping near
Nyquist. The published methods are Vicanek's matched second-order filters
([biquad fits](https://www.vicanek.de/articles/BiquadFits.pdf),
[shelving fits](https://www.vicanek.de/articles/2poleShelvingFits.pdf)) and Orfanidis's equaliser design.

**Analog-matched bands** (`modules/eq/gen_coefs.py`, generating `coefs.c`). The design runs offline, in floating
point. For each band, at each whole dB from -12 to +12:
1. Take the analog prototype: the RBJ cookbook's shelves (Q 0.71) and bell (Q 1).
2. Map its poles exactly, z = e^(sT), instead of through the bilinear transform.
3. Fit the numerator's power, which is linear in Vicanek's B0..B2, by least squares across the band (10 Hz to
   Nyquist, 600 log-spaced points, weighted so the error is relative). Vicanek's three-point match left 0.63 dB at
   5 kHz; the fit leaves 0.29.
4. Write the biquad in the SVF form E96 already runs. Simper's trapezoidal SVF realises any biquad: g and k come
   from the poles, m0, m1 and m2 from the numerator.

Worst error against the analog curve, 20 Hz to 20 kHz (`gen_coefs.py --report`):

| Band | E96 (bilinear, prewarped) | Matched |
|---|---|---|
| 100 Hz shelf | 0.00 dB | 0.00 dB |
| 250 Hz | 0.00 | 0.01 |
| 700 Hz | 0.03 | 0.01 |
| 2 kHz | 0.20 | 0.05 |
| 5 kHz | 1.11 | 0.29 (at 20 kHz) |
| 10 kHz shelf | 1.57 | 0.16 |

Interpolating between whole dB adds nothing measurable: the worst half-dB point is still 0.27 dB.

At run time a band's redesign is six interpolated table reads with no division. The correction is
(m0 - 1) v0 + m1 v1 + m2 v2, which is exactly 0 at 0 dB, so a flat EQ is still bit-exact and byte-identical to the
dry render.

**Which correction terms each band computes:**
- The low shelf's m0 - 1 is 0, so it computes two terms.
- The 250 Hz bell's m0 - 1 and m2 are at most 0.0004 (0.01 dB without them), so it computes m1 only.
- Dropping the 700 Hz bell's terms (0.003) cost 0.11 dB at -12 dB, so it keeps all three, as do the bands above it.

**Tests** (`tests/test_eq.c`):
- **Against the analog curve:** each band at ±12 dB is within 0.3 dB of the analog value at its centre. The bands
  that used to cramp are also checked above it: 5 kHz at 10 and 15 kHz, 10 kHz at 5, 16 and 20 kHz.
- **Retuned test:** the 10 kHz shelf at 16 kHz is ×3.21, not ×3.98. The analog shelf hasn't reached full gain there;
  E96's test expected ≈ +12 dB because the cramped design got there too soon.
- **Golden:** `0x4a78f98a`, identical in blocks of 1, 7, 32 and 64 and on both targets. Rendered first: no
  clipping, and bright and dark settings within 0.1 dB of E96's apart from the top end.

**Cost** (`bench_effect`, simulator estimate). Matching costs CPU, because the top bands compute three correction
products:

| Setting | E96 | Now |
|---|---|---|
| flat | 37.6 cycles a stereo frame (0.4%) | 37.3 (0.4%) |
| two bands moved | 385 (4.2%) | 443 (4.8%) |
| all six moved | 966 (10.6%) | 1156 (12.7%; worst block 13.5% while gliding) |

Code: 7.6 KB, plus 4.1 KB of coefficient tables. Every image's read-only data is placed in L1 (`op1.ld`), so linking
the EQ into the OS needs room agreed with Platform (parallel.md, "Budgets").

**A shared FFT** (`core/dsp`: `jim/dsp/fft.h`, `src/fft.c`). The FFT is meant for every module that needs one:
- **What it has:** a complex radix-2 FFT of up to 1024 points and its inverse, a real FFT of up to 2048 points, a
  Hann window, and a bin's level in dB.
- **Arithmetic:** all of it is `fixed.h` operations, so it's bit-exact across targets. The forward transform is
  scaled by 1/N and so can't overflow.
- **Tables:** the twiddles are a quarter-wave cosine in Q31, and log2 fractions serve the dB readout. Both live in
  their own object, `fft_tables.c` from `tools/gen_tables.py`. In `tables.c` they had pushed every OS image's L1
  data over by 1.6 KB, because the image links that whole object for the sine table; the device build failed until
  they moved.

Tests (`tests/test_fft.c`, both targets):
- **Accuracy:** at every size against a 64-bit reference DFT, forward within 2·bits + 2 LSB and inverse within 4N.
  Impulse, tone and real-against-complex are checked too.
- **Levels:** 0, -60 and -100 dB read within 0.03 dB; Hann reads -6.02.
- **Round trip:** within about 2.5 N LSB (1024 points: -118 dB). The error is a bias, not noise: each stage floors
  its halving and `q31_mul_q31` is 0–3 LSB low. Fine for analysers; mastering-grade FFT convolution would need an
  unbiased rounding mode first.

| FFT, simulator estimate (`bench_fft`) | Cycles | At 400 MHz |
|---|---|---|
| real, 1024 points | 269 260 | 0.67 ms |
| real, 2048 points | 577 267 | 1.44 ms |
| complex, 1024 points | 507 045 | 1.27 ms |
| dB of 512 bins | 128 442 | 0.32 ms |

**ABI 3: `idle`** (the owner's choice; ADR 0007's amendment). `draw` can't run an FFT: it's called once per
20-row strip (E89) with read-only state, and the main loop's stack is 4 KB. So modules may now have
`idle(state)`:
- **When:** called from the main loop once before each frame of their screen, with writable state.
- **Sharing with `process`:** state is handed over like a ring buffer.
- **The OS:** `os.c` calls it before a full present, and `audio.c` gives it the state. `JIM_MODULE_ABI_VERSION` is 3;
  existing modules only recompile.
- **Not exercised in the OS yet:** no module on screen has `idle` until the Core lane's effect slot hosts the EQ.
  The tests call it directly.

**The EQ's analyser:**
- **Input:** `process` writes the mono output into a 1024-sample ring in the module's bulk memory (12 KB with the
  FFT buffer). Without bulk memory there's no analyser, and the screen says so.
- **Spectrum:** `idle` runs Hann, then the FFT, then the largest bin per display column (64 log-spaced columns,
  20 Hz to 20 kHz). Each column rises at once and falls 1.5 dB a frame. About 1.1 ms of main loop a frame (an
  estimate from the parts above).
- **Curve:** the EQ's curve is an impulse through copies of the live bands and the mix, sent through a 2048-point
  FFT. It is redrawn only when a band or the mix moves (about 2–3 ms), so the picture is what the audio gets.
- **Screen:** the curve, the spectrum, a dot per band in its encoder's colour (shift-layer bands hollow), names
  and dB values, and wet % in orange. Checked by rendering it to a PNG.
- **Read by tests:** `jim_eq_spectrum` and `jim_eq_response`. A 1 kHz sine at -6 dBFS peaks in the right column
  within 1.5 dB; a +12 dB 2 kHz bell's curve peaks at +12 within 0.5.
- **Note:** a band's dot shows its setting; the curve shows the result after the mix and its neighbours.
- **Known limit:** below about 200 Hz the 1024-point FFT gives one 43 Hz bin per column, so the low end shows as
  steps. 2048 points would fix it at twice the cost.

`check.sh --device` (simulator only) passes, and the device image still links.

**Not done:**
- the session and device check, which wait for the effect slot (as E94 and E96);
- a parametric EQ (frequency and Q per band), which needs a band-selection UI;
- a hand-written band kernel;
- the FFT's unbiased mode.

## E98: The drumsynth, a drum-synth module, and the drum slot (2026-12-02)

**The ask.** The owner wanted a drum voice, "drumsynth like", inspired by Opus 2's SIM drum engine.

**What SIM is.** A third-party Opus plugin ("SIM by LizardMan"), not TE's stock engine. Its source is "not
published yet", so only its public description was used (its plugin page on oplug1 and Opus's plugin-kit docs,
`api.md`, "Drum engines"). Nothing of its code exists here to copy (ADR 0005).
- **What it is:** a drum engine of 24 keys, each with eight controls. The encoders edit the key played last: blue
  pitch, green decay, white sweep, orange noise; with shift, colour, shape, choke and drive.
- **Its page:** a physics box (its own idea, not taken).
- **Its cost:** 19.5% of an audio block, its page says, measured on the unit.

**The module** (`modules/drumsynth`, `org.jimos.drumsynth`, kind `JIM_MODULE_SYNTH`; named by the owner). SIM's control layout, with this
module's own sound:

| Control | What it does |
|---|---|
| pitch (blue) | the body's pitch: a sine, C1 to C8 (33 Hz to 4.2 kHz) |
| decay (green) | one exponential envelope to -60 dB, 10 ms to 2 s |
| sweep (white) | the body starts 0-4 octaves higher and falls to its pitch 8x faster than it decays |
| noise (orange) | body (0) to white noise (max) |
| colour (shift + blue) | the noise's band-pass (Q 1), 65 Hz to 13 kHz |
| shape (shift + green) | the body, waveshaped from sine towards square |
| choke (shift + white) | off or groups 1-3: a hit cuts the group's other keys within 8 ms |
| drive (shift + orange) | saturation, the drive's cubic (E94) |

- **Voices:** eight, one-shot. A key played again takes its own voice back. Otherwise a free voice, or the oldest.
- **Bus:** the voices sum at quarter scale through a soft knee at unity gain. A single hit is 0.3 dB softer, and
  coinciding hits saturate smoothly. Before the knee, a two-bar beat hard-clipped 156 samples; after it, none.
- **Controls take effect on the next hit.** A hit takes its key's controls when it starts. All eight controls are
  endless (`JIM_EVENT_TURN`) and edit the key played last.
- **Block size:** control rate is every 16 samples of a voice's own age, so output doesn't depend on block size.
- **Fixed point:** exp2 by a 33-point table; no 64-bit arithmetic, no floating point.
- **Lifetime:** a voice ends at -90 dB, after 1.5 times its decay. At first it ran to -126 dB, 2.1 times.

**The default kit:** 24 sounds designed in physical units, turned into controls by the mappings above: kicks,
snares, rim, clap, closed and open hats (choke group 1), three toms, cowbell, clave, shaker, crash, ride, zap, laser,
boom, blip, burst, metal, tick, thump. Rendered one by one (`audio_stats`), each lands where intended:
- kick 60 Hz, toms 103 / 148 / 213 Hz, boom 46 Hz;
- snares at 3.2 / 5.8 kHz, hats around 10 kHz;
- no clipping.

**The drum slot** (core/os, platform/sim). The OS had only synth and tape slots, so drum mode couldn't host a
module:
- **The slot:** `JIM_SLOT_DRUM` takes a synth-kind module. `audio.c` adds it to the synth through a 64-frame buffer
  (512 bytes, not 4 KB: L1 is tight), before the tape.
- **The keyboard:** it plays the instrument chosen last, synth or drum, as on the OP-1, and tape mode keeps it. The
  drum's keys are notes 36-59; the octave keys don't move them.
- **The simulator** loads the drumsynth. The unit's image doesn't yet: `platform/op1` is unchanged, so on the unit drum
  mode still plays the synth.

**A host bug found on the way.** At start the shell sent every named parameter's value, endless ones included. For
an endless control the host keeps no value (`module.h`), so the drumsynth read those zeros as edits and wiped its kit.
The tape never noticed. `jim_os_start` now skips endless parameters.

**Tests:**
- **`tests/test_drumsynth.c`**, host and Blackfin simulator:
  - **golden** `0x1b32c955`: a two-bar pattern with a choke, a retrigger, edits mid-way and an ignored note-off.
    Identical in blocks of 1, 7, 32 and 64.
  - **measured:** silence when idle; a crash finishes and is then exactly silent; pitch (110 Hz: 55 crossings in
    0.5 s); decay (-30 dB at half the decay, -60 at the decay, within 3 dB); choke; retrigger; voice stealing;
    edits and their limits; the screen's values.
- **Sessions:**
  - **`tests/ui/drumsynth.jss`** (new): drum mode shows the drumsynth; a key plays and selects; the encoders and shift edit
    the key played last; help; the keyboard keeps the drumsynth in tape mode. Three goldens, looked at.
- **`tests/ui/shell.jss`**: its "mode without a module" checks moved from drum to the mixer. The help golden
  differs only in the bar's mode name.

**Cost** (`bench_drumsynth`, simulator estimate). Copying each voice's values into locals and one specialised loop per
feature combination took eight voices from 21.3% to 12.6%, before the bus. The Q15 cube was part of it, and the
sound was unchanged to 0.1 dB.

| Voices ringing | Cycles a sample a voice | Of the audio budget |
|---|---|---|
| one kick (body, sweep, shape, noise, drive) | 203 | 2.2% |
| one open hat (noise) | 166 | 1.8% |
| four | 165 | 7.2% |
| eight (the worst case) | 145 | 12.8% |

Code: 10.4 KB (-O3; the eight loop variants).

**Heard through the whole OS:** a two-bar beat played by `jimos-sim` (drum mode, the keyboard, the drum slot) and
written with `--wav`. It peaks between -0.2 and -2.2 dBFS, with no clipping.

**Not done:**
- the unit: linking the drumsynth into the OS image needs L1 room agreed with Platform, and the owner's go-ahead for
  device tests;
- kit storage (none until storage exists);
- an LFO on the controls (M4.7);
- a screen of its own beyond the values and key strip.

## E99: The slot graph, stage 1: channels, effect chains, the master, CPU meters (2026-12-02, platform lane)

**Why.** The signal flow the owner set out (docs/plans/signal-flow.md):
- effect chains on every channel and on the master, "unlimited within CPU";
- the drive (E94) and EQ (E96, E97) playable, after waiting for a slot.

The design is ADR 0008.

**What was built.**
- **The graph** (`core/os/src/audio.c`):
  - **Units:** three channels (synth, drum, input), the tape and the master.
    A channel is its source, then up to 8 inserts; the master has up to 8
    effects.
  - **Order:** each 64-frame chunk, the active channels are processed and
    summed with saturation, then the tape, then the master's effects.
  - **Changes:** inserts and removals travel in the same queue as the
    events, so the audio path applies them between blocks, in order.
  - **Memory:** a removed effect's memory is freed only once the audio path
    has passed the removal.
  - The input channel has a source of its own (`JIM_SLOT_INPUT`). Without
    one, the input passes through as before.
- **Memory** (`arena.c`): a fast region and a slow one, first-fit, freed
  blocks merged. On the unit, 4 KB in L1 data bank A's upper half and 2 MB
  of SDRAM. `jim_hal_clear` zeroes a module's memory: stores in L1, memory
  DMA in SDRAM (E40, E63).
- **CPU meters:** `jim_hal_cycles` (the CYCLES register, in L1) times every
  `process`. A window is one second of audio, and the result is per mille.
  - The effects page shows the effect's share next to its name.
  - The unit logs every module's share every 10 s.
  - Bypassing an effect over budget comes next, now that the figures exist.
- **The UI** (`os.c`):
  - In synth, drum and master modes, T1 is the source and T3 the effects
    page. T3 again steps to the next effect, then "+" (the browser), then
    round.
  - On the browser, blue chooses and a blue press adds. Shift + T3 adds
    after the effect shown. Lift removes.
  - The master mode is its effects page.
  - The breadcrumb says which effect of how many: "synth / 2/3 drive 2.5%".
  - Parameter values now live with each place, so they follow an effect when
    the chain shifts.
  - The EQ's `idle` (ABI 3) and `draw` run through the host for the first
    time.
- **On the unit:**
  - the drive and the EQ are registered;
  - the EQ's coefficient tables and the FFT's go to SDRAM;
  - the read-only data of the code already in SDRAM (strings, mostly) goes
    to SDRAM too: L1 data was 1.7 KB over;
  - the main-loop half of `audio.c`, and the EQ's analyser and screen, are
    `JIM_COLD`;
  - the FFT library runs from SDRAM.

  L1 code is 28.6 of 48 KB; the drive's and EQ's audio code is the 6.7 KB
  added since E95. No audio-path code calls into SDRAM.

**Tests.**
- **`tests/test_graph.c`:**
  - order (x2 then +1000 differs from the reverse);
  - channels summed before the master;
  - each channel's own chain;
  - live insert and remove;
  - memory reused after a removal;
  - the chain's cap and the refusals;
  - the CPU arithmetic, with a fake counter: 10% read as 100.
- **`tests/ui/effects.jss`:** the whole UI flow, with two goldens looked at.
- **`shell.jss`:** the master mode now expects its effects page.
- `check.sh --device` passes.

**On the unit (RAM run).** Drive and EQ on the synth and a drive on the
master were added with the keys while a chord played, all logged ("added
drive"…). Over the last second of a 10 s report:

| Module | Per mille |
|---|---|
| synth / sub | 1 (no notes that second) |
| synth / drive | 25 |
| synth / eq | 140 (bands moved) |
| tape | 71 |
| master / drive | 25 |
| **all** | **262** |

The audio interrupt's own figure: 270–301 mean, 327 worst; late 0, `ppi`
0800. The EQ's screen with its analyser costs 5.5 ms of drawing a frame
(from SDRAM), and frame pacing takes it.

**Next (stage 1's rest, then stage 2):**
- bypass over budget, and a message;
- the input channel's own module;
- saving chains, which waits for storage;
- then the mixer slot (any number of tracks, the owner).

## E100: The effects list: the owner's redesign of the effects UI, ABI 4 (2026-12-02, platform lane)

**The ask (the owner).**
- T3 no longer cycles: it shows the last effect, or the first, or "no effect,
  shift + T3 to add".
- An effects list, open with shift + T3:
  - blue scrolls, shift + blue reorders;
  - an orange click adds, through a list of the available effects, then opens
    the new effect's page;
  - shift + orange click deletes after a pop-up;
  - white turns the highlighted effect's dry/wet.
- The list's controls are the module's to declare, not a host dry/wet. "99%
  of the time it should be a dry wet", and green can take a second control.

**What changed.**
- **ABI 4,** an ADR 0007 amendment: `jim_module.listed[2]` holds the
  parameters the white (`[0]`) and green (`[1]`) encoders turn on the list,
  each its number + 1, 0 for none. The drive and the EQ list their mix.
- **`jim_os_move`:** moves an effect one place, applied between blocks like
  insert and remove.
- **`os.c`:** the views are the effect's page, the list, the effects to add,
  and the delete pop-up. T3 shows the effect last shown. A mode change goes
  back to the page. ADR 0008's UI section is rewritten.

**Tests.**
- **`test_graph`:** moves both ways, and a move past either end refused.
- **`effects.jss`,** rewritten for the new flow:
  - "no effect";
  - the list with only "add new effect";
  - adding by orange clicks, straight to the effect's page;
  - the list opening on the effect shown;
  - a blue click back out of the effects to add;
  - T3 and T1;
  - white turning listed controls, seen on the effect's page;
  - shift + blue moving the drive, but never past "add";
  - the pop-up kept by a blue click and confirmed by an orange one;
  - drum and master.

  Goldens looked at: `effects-none`, `effects-list`, `effects-confirm`.
- `check.sh --device` passes.

**On the unit (RAM run).** The same flow with the keys over USB: the drive
and the EQ added with orange clicks, the list reopened, and white turning the
EQ's dry/wet to 70, shown in its row.

**Follow-up (2026-12-02, the owner).**
- **An arrow on every effect row,** since an orange click opens it.
- **Listed controls on every encoder but blue:** green, white and orange
  (`listed[3]`, ABI 4 amended before any release). Each is drawn as a small
  bar in its encoder's colour, filled to its value, left of the arrow. The
  list widget gained the bars (`jim_ui_row.bars`); the selected row's values
  are recorded as `list.green`, `list.white` and `list.orange`.
- **The drive and the EQ list only their mix, on orange.**
- **Help, held, explains the row the cursor is on:** each bar's control and
  the encoder that turns it, an orange click opening it, shift + blue moving it,
  shift + orange click deleting it. On "add new effect" and among the effects to
  add, help says how adding works.

`effects.jss` checks the orange bar turning, the white encoder doing nothing
on an effect that lists nothing there, and both kinds of row help. Goldens
looked at: `effects-list`, `effects-row-help`.

**Seen on the unit: the picture shifted** after a RAM run sent while the
owner was playing. That's the video underrun of E40 and E63: the loader's
copies and the audio load together starved the panel's DMA, and the shift
lasts until a restart. A lead for the RAM-run loader: quiet the audio before
copying. Not yet done.

**Follow-up (2026-12-02, the owner): icons, orange, left to right.**
- **Orange, not red.** The fourth encoder is orange everywhere. Every "red
  click", "red edits" and "red arrow" about it, in code, tests and docs, now
  says orange. The real reds stay (the diagnostic colour bars, the panel's
  red tint in E26–E28, and the test that "red" isn't an encoder name).
- **Help in icons** (`jim_ui_hints`, `jim_ui_icon`, `jim_ui_icon_shift` in
  the UI kit):
  - a turn is the encoder's disc with two arrows going round it;
  - a click is the disc with eight rays;
  - shift is an up arrow;
  - lines are in columns (shift, icon, text), recorded as `hint.N` ("shift+
    orange click: delete it").
- **Animated** (`jim_ui_set_time`): the arrows go round (a turn in about a second) and
  the rays burst out two steps, then pause (every 512 ms; powers of two only, since a division needs a helper the UI kit doesn't link on Blackfin), kept within their
  line. The shell redraws while help's icons or the delete pop-up show; the
  frame clock caps that at 30 a second.
- **Left to right:** help on the effects list is titled with the cursor's
  place ("effects / drive"). Its lines go blue turn (scroll list), shift +
  blue turn (move it), each listed control (orange turn: mix), orange click
  (open it), shift + orange click (delete it). On "add new effect", among the
  effects to add, and in the delete pop-up, the same order.

Frames 90 ms apart were looked at, enlarged: the arcs turn, the rays burst
and pause.

**Release (2026-12-02).** `SOUND9.OP1` (package sha256 9d3b5b9d…) is `main`
at a38457c. It is SOUND8 plus:
- **the instruction cache and code in SDRAM,** with the watchdog's NMI
  restart (E95, including the PLL kept in L1 for anomaly 05000475);
- **the slot graph:** effect chains on the synth, the drum, the input and
  the master, live add, remove and reorder, and per-module CPU meters (E99);
- **the effects list,** with listed controls as bars, help in animated
  icons, and orange (E100);
- **the drive and the EQ,** with its analyser (E94, E96, E97);
- the drum synth isn't in the unit's image yet: the drum slot is
  simulator-only (E98).

Checks before release (first-flash.md):
- `check.sh --device` passes.
- The four safety-net images each came back by themselves on the unit and
  were reported by the next boot: hangtest (hung), nmitest (the fourth NMI's
  restart, reported as a hang), crashtest (misaligned data access), stalltest
  (the audio stopped for 2 s).
- It is gated.

**Follow-up (2026-12-02): the help audit (the owner).** Every help screen now
follows the same rules (docs/plans/ui-kit.md):
- **Module pages** (sub, sine, drive, EQ, tape, drumsynth): help is built by
  the host from the declared controls. A line per encoder's turn, with its
  shift parameter on the same line; a line per click, with its shift tap;
  then the module's notes; then, in synth, drum and master modes, the T
  keys. Before, each module wrote four lines of its own, worded differently
  ("blue: drive", "blue scrub; shift: slide take", "blue green white: 100
  250 700"). The modules' `help` lines are now notes only (an ADR 0007
  amendment). The tape fits its eight controls, the bounce click and its
  keys in seven lines.
- **The effects list:** "blue turn: scroll list | shift: move it", then
  "blue click: back" (new: leaves the list for the effect shown), the listed
  controls, then "orange click: open it | shift: delete it". On "add new
  effect" and among the effects to add, there is also a blue click back.
- **The delete pop-up:** "blue click: keep it", "orange click: delete it",
  then "any other key: keep it".
- **"No effect":** the page shows the orange click icon with "add an effect",
  and an orange click now opens the effects to add.
- **Settings** had no help; now it has "settings / <row>": blue turn and
  click, then orange: "change it", or "open it" on the finder's row.
- **The safe-area finder** labels its own controls on screen, and help closes
  it; unchanged.
- **The hint widget** (`jim_ui_hints`) draws a control's shift variant in a
  second column on the same line. `hint.N` records both ("orange click: open
  it | shift: delete it").
- **Wording:** "a orange" from the earlier rename fixed to "an orange".

Sessions updated and extended (`effects.jss`: no-effect help and its orange
click, blue click back from the list and from the effects to add;
`settings.jss`: its help). Five goldens looked at.

## E101: The picture shifted on the EQ's page: its analyser's FFT in SDRAM (2026-12-02, platform lane)

**The report (the owner).** "A lot of screen shifting… if I play around with
something like eq long enough I get a screen shift". It also showed up after
a RAM run, which inherited the underrun from the run before.

**The log.** Under SOUND9, from NAND:
- the EQ was added at 190.2 s;
- `PPI/DMA status 00092800` came at 195.7 s. 0x2000 is the PPI's underrun:
  the E40/E63 shift, which lasts until a restart;
- drawing took 8.5–9.9 ms a frame on the EQ's page.

**Reproduced on the unit** (`jimos do`: the EQ added to the synth, a chord
held, three bands moved every 1.5 s): the underrun came after 9 s.

**Isolated.** The same image with the shell's `idle()` call removed (a test
build, not committed): no underrun in 60 s, with the EQ's drawing and audio
unchanged. So it's the analyser:
- `idle()` ran a 1024-point FFT for the spectrum, and a 2048-point one for
  the curve after a change, on an 8 KB buffer in the EQ's bulk memory, which
  is SDRAM;
- the FFT's twiddle tables were in SDRAM too, moved there in E99.

Thousands of uncached core accesses to SDRAM in a burst, 30 times a second:
the traffic E63 forbade, starving the panel's video DMA.

**The fix.**
- **`jim_module_config.idle_scratch`** (no ABI version change; an ADR 0007
  amendment): fast memory a module may use only inside `idle()`, shared, its
  contents not kept. On the unit it's the screen's 16 KB strip buffer (E89),
  which only `present()` draws into, and `idle()` runs before `present()`,
  never during it. The simulator gives 16 KB of its own. The host passes it
  in every module's config (`jim_os_idle_scratch`).
- **The EQ** runs both FFTs there when it fits (8 KB, aligned). It reads its
  1024-sample ring from bulk once a frame and works in L1.
- **The FFT's twiddles** (2.2 KB) are back in L1 `.rodata`: bank B had the
  room.
- **`test_eq`:** the analyser in the scratch gives bit-identical spectrum
  and curve values to the bulk path.

**On the unit.** The same workout for 120 s: no underrun, `ppi` 0800. The
audio mean was 27.5%, worst 29.4%, late 0. Drawing took 6.3 ms a frame with
the spectrum live.

**The rule, for every module** (AGENTS.md):
- Never work in bursts on big memory (SDRAM on the unit).
- Do heavy main-loop work in `idle_scratch`: copy in, work there, copy out.
- On the audio path, a sample at a time is fine: the tape reads eight tracks
  that way (E90), and the EQ's ring writes do too.

**Not yet:** a data cache. The stock application runs bank A's upper half
as one (`DMEM_CONTROL` 0x101b, E11). It would make SDRAM data access cached
for every module, but bank A's upper half holds the core's state and the
arena now. Worth weighing once memory is planned per module.

## E102: One soft clip, one crossfade, one filter step in core/dsp (2026-12-02)

**The question.** The drive, the drumsynth and the EQ each wrote out the same
pieces of DSP. Are the copies the same bits, and can each be one operation in
`core/dsp` at no cost in cycles or L1?

**The copies.**

| Piece | Where | Same bits? |
|---|---|---|
| cubic soft clip, `g + (g - cube) / 2`, cube in Q15 | drive `shape`, drumsynth `soft_clip` and its bus knee | yes; only the gain stage before it differs, and stays in each module |
| half-scale dry/wet mix | drive `mix_level`, drumsynth's noise blend, EQ `wet_dry` | yes |
| SVF step | `jim_svf_lowpass`, drumsynth's noise band-pass | yes |
| SVF step | EQ's bands | no: the low-pass sum is one product `g v1`, not `a2 ic1 + a3 v3`; other rounding |

**What was built.** `q31_soft_clip` and `q31_crossfade` (`jim/dsp/fixed.h`),
`jim_svf_step` and, for the EQ's form, its own exactly specified
`jim_svf_step_g` (`jim/dsp/svf.h`); `JIM_INLINE` in `fixed.h` for the macro
three modules defined. Each operation is checked against 64-bit references
(`tests/support/reference.h`) on edge cases and sweeps, on the host and in the
Blackfin simulator. Measured bounds: the soft clip is within 2^-15 of
`1.5g - 0.5g^3`; the crossfade within -8..+1 LSB of
`a + floor(mix (b - a) / 2^31)`; the two filter steps within 2^-22 of each
other on an impulse.

**Cost** (simulator cycles, an instruction-level estimate; a 32-frame block).
The soft clip and crossfade changed no instruction in any object. The filter
steps, as plain `static inline`, did:

| Benchmark | Before | Steps `static inline` | Steps `JIM_INLINE` |
|---|---|---|---|
| drumsynth kick | 6502 | 6534 | 6502 |
| drumsynth open hat | 5328 | 5392 | 5328 |
| drumsynth eight voices | 37183 | 37401 | 37183 |
| eq, two bands moved | 14233 | 14049 | 14233 |
| eq, all six, half wet | 37965 | 37093 | 37965 |
| L1 `.text` of jimos-os.elf | 27128 | 27104 | 27128 |

Inlined late, the same source gets another register allocation in loops that
already spill: worse in the drum, better in the EQ, by luck either way. The
steps are `JIM_INLINE`: the objects are then the code they were (two
registers' names and the order of two stores differ), so every figure,
golden hash and the L1 size are unchanged.

**Not taken.** The EQ's 2.3% with a late-inlined `jim_svf_step_g`: it is
register-allocation luck, not a property of the operation, and would make
the two steps differ for no reason an author could follow. Worth a look if
the EQ's band loop is ever tuned on purpose.

## E103: DMA before the core on SDRAM: the picture can no longer shift (2026-12-02, platform lane)

**Question.** The picture shifts whenever the core streams through SDRAM
while the panel's video DMA reads its frame there (E40, E63, E101). Each time
we moved the offending work into L1 and added a rule for module authors. The
owner asked for the systematic fix instead: is the rule a patch?

**The manual.** HRM rev 1.2 p2-8: on the external bus the order is a core
locked access, then an *urgent* DMA, then the core, then a normal DMA. A DMA
channel turns urgent only once its FIFO is already empty (p6-48): for the
panel's PPI that is the underrun itself. `EBIU_AMGCTL`'s CDPRIO bit (p7-18 to
p7-20, fig. 7-6; p7-43 for the SDRAM controller; p2-12) puts every DMA
request, the memory DMAs included, before the core's. Reset value 0x00F2.
**The evidence.** The stock application runs with 0x01F2: the reset value
plus CDPRIO (E23's register snapshot, read in E43/E44). TE-BOOT leaves the
reset value. A core register, no chip or pin (SAFETY.md).

**Change.**
- `jim_op1_sdram_dma_first()` (bulk.c) sets CDPRIO, read-modify-write, at
  the top of `main` (after the instruction cache), so every jimos-os image,
  and every RAM run, has it. A reset brings back 0x00F2.
- `jimos-os-bursttest`: jimos-os whose main loop, from 10 s to 30 s after
  start, writes 64 KB of SDRAM back to back and then reads, changes and
  writes it back, in order, every pass. It logs every second: passes, `EBIU_AMGCTL`, and
  `PPI_STATUS`/`DMA0_IRQ_STATUS`. With `-DJIM_TEST_BURST_MODE=2` it clears the
  bit instead (the comparison: a RAM run inherits it from the image before).

**Results (device, 2026-12-02).**
- Scattered accesses (4096 read-modify-writes, each in another SDRAM row,
  per pass) never underran, even core first: each waited for its row, so the
  core never kept the bus busy. E101's FFT and E40's copy were sequential,
  in open rows.
- Sequential bursts, core first (`amgctl 00F2`): the PPI underran within the
  first second (`ppi 2800`). The picture shifted and kept shifting, and an
  unbounded run also lost USB (its main loop, about 4.5 ms a pass, too slow
  for USB to reconnect after a RAM run).
- Sequential bursts, DMA first (`amgctl 01F2`): no underrun in two 20 s runs
  (`ppi 0800` every second), audio late 0. The burst made 156 passes a
  second against 222 core first: the core, streaming nothing but SDRAM, got
  about 30% less done while the video and audio DMA went first.
- The real cost, jimos-os with the EQ added, a chord held and three
  encoders turned for a minute (E101's case), the same session each way:

  | | Core first | DMA first |
  |---|---|---|
  | audio CPU, mean / worst (per mille) | 273 / 280 | 274 / 283–289 |
  | longest present (draw) | 6.0–6.1 ms | 6.2–6.5 ms |
  | longest tick (the EQ's analyser) | 15.5–16.0 ms | 15.4–16.3 ms |
  | late audio blocks | 0 | 0 |

  About 1 per mille of audio and 0.3 ms on a redraw, against a picture that
  can't be starved.
- An owner report of "shifted" in the first DMA-first run was the earlier
  core-first run's shift, inherited: a RAM run doesn't restart the panel. The
  bounded runs read the flag instead of the screen.

**Decision.** CDPRIO on, always. AGENTS.md's rule 5 is now advice for speed
(L1 is still about ten times faster), no longer a correctness rule.
`jimos-os-bursttest` joins the release checks (docs/first-flash.md): `ppi`
must stay 0x0800 through the burst. The data cache remains the performance
answer for SDRAM-heavy modules (samplers, the tape), not the screen's.
Underrun recovery (restart the PPI at the next frame on UNDR) stays possible
as a second net, not needed now.

**SOUND10.OP1 released (2026-12-02):** main at e029d3c (the help audit, E101, the cleanup, E102, E103). Copied while
the unit was already in TE-BOOT's disk mode, so the five safety-net checks ran on the installed SOUND10 right after:
hangtest, nmitest, crashtest and stalltest each brought the unit back by itself and were reported by the next boot;
bursttest showed `amgctl 01F2` and `ppi 00080800` on all 20 burst lines.

## E104: Help with every button an icon, the mode keys' fresh start, and blocks the screen skipped (2026-12-02, platform lane)

**The owner's review of SOUND10:** icons that didn't move; help that still said "shift + T3"; titles that
overflowed; long help (the tape's) cut off; a mode key that came back to the last effect; parts of the help box and
the EQ's curve sometimes not drawn on the unit; the EQ's analyser seemingly before the EQ.

**Changes.**
- **Every icon moves.** The UI kit notes when a frame draws an icon (`jim_ui_animated`); the shell keeps drawing
  frames while one is shown, anywhere (it did only on the effects lists). A page without icons still draws none: 2
  frames a second idle in the simulator, 33 with an icon.
- **Every button an icon** (`jim_ui_key_icon`): a key cap with its mark, bursting like a click. The T keys sit in a
  row along the bottom of help as numbers ("1: sound", shift's below). The number keys show their marks (in, out,
  loop in green; the tape tricks in orange), and lift, drop, split, the transport, the mode keys theirs.
- **ABI 5, `key_help`** (ADR 0007 amendment): a module says what each key it takes does; the tape now lists all of
  them (m1 and m2 left out until they're settled, the owner).
- **Help's title is small**, under a rule. **Long help scrolls with blue**: a blue turn icon at the top right and a
  bar down the right edge; help opens at its top; the turn goes to help, not to the module.
- **A mode key opens the mode's main page**, and the mode left forgets its place (the effect T3 showed, the list's
  row), as the stock firmware does.
- **Under help, a module's screen isn't drawn, nor its `idle()` run.** On the unit, help over the EQ cost 8.1 ms a
  redraw, 30 a second once its icons moved; now 5.8 ms, and the EQ's FFTs (up to 16 ms a frame) wait until help
  closes.
- **The unit's block checksum** (`hal_op1.c`): each 32 x 20 block of a strip is copied into the frame only when its
  checksum changed. It was rotate-by-5-and-add over 32-bit words, whose rotations repeat every 32 words, two rows of
  a block: content moved by two rows, or changes that cancel within those classes, summed the same. Fourteen
  simulator screens (help, the EQ, tape, drum), every changed block between every pair checked with the unit's
  function in Python: **188 of 11,316 changed blocks collided**, and those blocks kept their old pixels on the panel
  (the help box part-drawn, the EQ's curve missing). FNV-1a over the words: none. Cost on the unit: about 0.5 ms a
  full redraw (help over the EQ, 8.1 ms with the old sum, 8.4–9.0 with the new, before the change above).
- **The EQ's analyser is after the EQ**, as it was: `test_analyser_after_the_eq` shows a 12 dB boost as 12 dB more
  in its column. On a loud signal a +12 dB boost clips at full scale, so the analyser can't show it rising.

Tests: `effects.jss` (the mode keys' fresh start, the T keys' hints), `tape.jss` (the tape's help, scrolled to its
end, with the tape not moving), `shell.jss`; goldens redrawn and looked at.

**Then, the owner's change of heart: orange scrolls every list** (help, settings, the effects lists and the effects to
add; shift + orange moves an effect), because the hand rests on orange while playing. `listed` moves left to blue,
green, white (ABI 5, ADR 0007), white changes a setting, and the list's cursor, help's scroll icon and its bar are
orange. Clicks are unchanged: orange enters or confirms, blue goes back.

**The EQ's two scales (the owner: "does it show the post-EQ spectrum?").** It did; on the unit, holding C4 and cutting
or boosting 250 Hz by 12 dB moved the bars under it about 10 pixels while the curve moved 38: the spectrum spanned
96 dB and the curve 30 dB over the same height. Now both span 48 dB (the owner's choice): a 12 dB cut moves the bars
as far as the curve. The cost: only the top 48 dB of the spectrum show, so a quiet patch (this one peaks near -20
dBFS) shows only its strongest partials. Then the owner chose bigger moves: both on the curve's own scale, 30 dB over
the graph (+-15 dB for the curve), the spectrum's top 30 dB.

**The LEDs dipped out (the owner).** `jim_leds_vu` ran every main-loop pass with `jim_op1_audio_heard()`, which returns
the audio's peak since the last call and resets it; but only one call in 30 ms (TICK_MS) was used. So the meter saw the
last pass's sub-millisecond window, and peaks elsewhere in the 30 ms were thrown away. It now keeps the loudest between
ticks.

**SOUND11.OP1 released (2026-12-02):** main at 282c223 (E104's help, orange scrolling, the empty state, the mode keys,
the block checksum; the EQ's scale; the LEDs; the 10 min timeout; settings left with a mode key).
`scripts/check.sh --device` passed; the five safety-net images ran on the unit before the copy: the four restarts
came back by themselves, each reported by the next boot, and bursttest's 20 lines all read `amgctl 01F2 ppi
00080800`.

## E105: The guard: over budget, the newest effect bypassed (2026-12-02, platform lane)

ADR 0008's amendment. On the unit (jimos-os from RAM), a 4-note chord on sub, adding EQs (141 per mille each): five
went in (843 per mille in all, audio late 0); the sixth was refused ("refused: over budget", "can't add eq"). Then 8
notes held (sub 67 -> 134 per mille): the audio's worst block reached 928 per mille, the guard bypassed the newest EQ
within the second ("over budget: bypassed eq"), and the load settled at 782/785 per mille; **0 late blocks
throughout**. `test_graph`'s `test_guard`: the newest first, the next on a further overload, adding refused over
budget, a removal re-enables. Seen on the way: at 843 per mille the screen's presents took 22-34 ms (the audio
interrupt preempts drawing); the insert limit may want to come down for a smooth UI.

## E106: The SDRAM is 64 MB; the slow arena moves above the loader (2026-12-02, platform lane)

**Question.** system-budget.md says 64 MB (op1-sdk's meminfo); op1.ld mapped 44 MB and the M5 lanes planned for 32.
**The manual:** EBIU_SDBCTL (HRM p7-61, at 0xFFC00A14) bits 3-1, EBSZ: 010 is a 64 MB bank (table 7-5, p7-26).
**On the unit:** JimOS now logs it at boot (read only): `sdram: EBIU_SDBCTL 0025, 64 MB`, as TE-BOOT sets it (E-era
op1emu traces: 0x25). A throwaway image wrote a distinct word every 1 MB from 0x02C10000 to 64 MB, read each back
and read the address 32 MB below before and after: `bad 0 wrapped 0`. The memory is there and doesn't alias.
**Change:** op1.ld's `.slow` (NOLOAD) from 0x02C10000 to 64 MB, 19.9 MB, above the RAM-run loader; the slow arena
(effects', samplers', the recorder's memory) is that instead of 2 MB of `.sdram`. The image's blocks are unchanged
(no fill for a NOLOAD section). The simulator's arenas match the unit's (4 KB fast, 19.9 MB slow). An EQ placed
there runs normally.
**Seen on the way, not explained:** two RAM runs started on top of earlier RAM runs answered USB slowly (a
screenshot 3.5-12 s against 0.4 s); a RAM run on a freshly booted unit, the same build, didn't. Watch for it.

**The EQ's bars on the curve's 30 dB scale showed nothing for ordinary playing** (a chord's partials near -30 dBFS,
the scale's floor with its top at 0 dBFS). The spectrum's top now follows the loudest column, 3 dB above it, up at
once and easing down 0.25 dB a frame: the 30 dB shown are the 30 that matter, still one scale with the curve. On
the unit: a chord fills the graph; 250 Hz cut 12 dB drops the bars under the dip as far as the curve.

## E107: The delay and the reverb (2026-12-02, effects lane)

**Why.** M5's effects (docs/plans/m5-effects.md): a delay and a reverb, ABI 6 effects with `JIM_FLAG_TAIL`, their
lines in bulk (SDRAM on the unit).

**`jim/dsp/ring.h`** (the lane's file in core/dsp): a ring of 32-bit words, read (`jim_ring_get`: a run `back`
words behind the head) and written (`jim_ring_put`) in bursts, the wrap a compare. Pure copies, so its semantics
are exact; `tests/test_ring.c` checks the edges (back 1 and = length, count 0 and = length, a one-word ring, both
wraps) and a sweep of random gets and puts against a model keeping every word written. Its loops carry
`#pragma GCC unroll 1`: at -O3 GCC otherwise peels a loop it knows runs at most 16 times into a chain of tests.

**The delay** (`modules/delay`, `org.jimos.delay`).
- Stereo, one ring of words each a frame (left and right as rounded Q15 halves): 2 s, 345 KB of bulk.
- Each 16-frame sub-block reads the run of words it needs in one burst into fast memory (`audio_scratch`, or the
  end of bulk without one: the same bits) and writes its 16 words in another (E103: bursts are only slow now).
- Controls (the stock layout, guide p54): time / sync, feedback / ping-pong, tone / wow, mix (orange; listed on
  white with time and feedback). Green pressed: hold.
- The time glides, at most half a frame a frame: turning it bends the pitch like tape (the owner: fine). Its
  target is a whole frame, so a settled delay reads words without interpolating.
- Two loops, the same bits: the general one (anything gliding, ping-pong, wow, hold) and the usual settled one, a
  side at a time as the drive does (both sides at once spilled the Blackfin's registers).
- Repeats go through `q31_soft_clip` (2/3 of the feedback folded into its coefficient): unity when quiet, loud
  repeats round off. Feedback tops at 0.98; hold writes the raw read back (bit-exact loops, `test_hold_exact`).

**Tests** (`tests/test_delay.c`, host and Blackfin simulator): an impulse back at exactly 22050 frames (sync 1/4
at 120 BPM), the second at the feedback's level; hold within 0.1 dB over 10 s with another note playing, and
bit-exact on a whole-frame loop; at the top feedback with ping-pong and wow, every second quieter; the time from
2 s to 10 ms with no step over 1/64 of full scale; short bulk a shorter time, none the input exactly; the golden
(sub chords, events on odd frames, a second of tail), the same at blocks of 1, 7, 16, 32, 512 and with the
scratch in bulk.

**Cost** (`bench_effect`, simulator: instruction-level, no SDRAM model; the unit's SDRAM costs more, to measure):

| | cycles a stereo frame | ‰ of the audio budget |
|---|---|---|
| delay, settled (defaults) | 148.9 | 16 |
| delay, ping-pong, wow, high feedback | 347.0 | 38 |
| delay, time gliding | 339.7 | 37 |

L1 code (Blackfin, -O3): the delay's audio path is 3.6 KB (`process` 2.6 KB, `run_side` 0.5 KB, `handle_event`
0.6 KB); `init` is cold. State 100 bytes (L1, the fast arena).

**The reverb** (`modules/reverb`, `org.jimos.reverb`), the plan's FDN.
- The mono sum, a low cut, a pre-delay (17 frames to 100 ms), four allpass diffusers (210, 158, 561, 410 frames;
  0.75, 0.75, 0.625, 0.625 as shifts), then four lines (1601, 2053, 2459, 2953 frames at size 1, x0.25 at size 0)
  through a one-pole damping each and their gains, mixed by a Hadamard matrix (adds and a shift). Each gain is
  2^(-L log2(1000) / (RT60 fs)), from exp2 tables, so the decay time is what is set.
- All lines Q31 (a frozen tail recirculates for ever), 59 KB of bulk; each 16-frame sub-block reads and writes
  every line in bursts, as the delay does. A length glides (at most 1/8 frame a frame) to a whole frame: a
  settled line isn't interpolated, which would dull the tail on every pass (and fade a frozen one: the first
  build's freeze lost 1 dB in seconds).
- Out: mid (l0 + l2) / 4 and side (l1 - l3) / 4 times the width. The first try, left l0 + l2 and right l1 + l3,
  left the tail anticorrelated (-0.6: the input's signs into the lines); this pairing gives an impulse's tail the
  sides within 1 dB and correlation under 0.1. Fully wet it is about as loud as dry at a 4 s decay.
- Controls: size / pre-delay, decay / width, tone / low cut, mix; green pressed: freeze (the gains to 1, the
  damping open, the input's gain to exactly 0).
- **Speed, step by step** (simulator, settled): 1215 cycles a frame as first written, then 758 with the glides'
  values in locals (the outputs, q31 too, made the compiler reload state after every store), 510 with every
  frame's work in passes over the sub-block and no glides when settled, 464 with mid/side (one multiply for the
  width), 438 with a static silence for a null input (-O3 had copied every loop for null and not). The rest is
  13 `q31_mul_q31` a frame (about 10 instructions each with their register moves): a q31 x q15 fast path in
  fixed.h would be the next step.

**Tests** (`tests/test_reverb.c`): the measured RT60 (Schroeder's backward integration, T30) 220, 940 and 2820 ms
set 200, 1000 and 3000 (within 15%); the longest decay quieter every second; frozen 60 s (4 in the Blackfin
simulator, which also skips the 3 s decay and the scratch-in-bulk render: its 300 s limit) within 1 dB; frozen, a loud new input changes only the dry part; width 0 both sides identical, full
width the tail's correlation under 0.5; silence after a tail below 2^-23; no or short bulk the input exactly; the
golden, and the same at blocks of 1, 7, 16, 32, 512 and with the scratch in bulk.

**The LFO** (`modules/lfo`, `org.jimos.lfo`, `JIM_MODULE_MODULATOR`): the module only; its routing (the host
adding the offset to a target, T4's lists) is the Platform lane's. Rate 0.05 to 20 Hz; depth -100% to +100%
(the middle none); params 2 and 3 null (the host's target); shift: sync (off, 4 bars to 1/32, locked to the
clock's position at each new block), shape (sine, triangle, saw up, saw down, square, random), retrigger (free,
note), start phase. `tests/test_lfo.c`: each shape at 0, 90, 180, 270 degrees; 200 cycles of 20 Hz in 10 s and
the 0.05 Hz saw halfway at 441000 frames; depth's middle 0 and below it inverted; retrigger; the same output
whatever the split of frames; synced, the saw within 0.2% of the clock's place in the beat over 400 blocks.

**Cost** (`bench_effect`, simulator; no SDRAM model):

| | cycles a stereo frame | ‰ of the audio budget |
|---|---|---|
| reverb, settled (defaults) | 438.0 | 48 |
| reverb, size gliding (every line interpolated) | 772.2 | 85 |
| LFO, a modulate() a 32-frame period | 100-123 a period (3.8 a frame) | 0.4 |

L1 code (-O3; since E109 module code runs from SDRAM through the instruction cache, so this is not a constraint): the reverb's audio path about 5.8 KB (`process` 4.4 KB, `read_line` 0.6 KB, `shape`,
`set_param` and `handle_event` 1.3 KB); state 276 bytes; its scratch 720 bytes of `audio_scratch`. The LFO 0.8 KB.

**What the host needs to do** (the Platform lane; this lane doesn't edit core/os or platform/):
- Put `jim_engine_delay` and `jim_engine_reverb` in the effects catalogue (sim and unit) and `jim_engine_lfo` in
  the modulators' (T4). Their bulk: 345 KB and 59 KB from the slow arena; their `audio_scratch` at least 256 and
  720 bytes (ADR 0009 gives 1 KB).
- `JIM_FLAG_TAIL`: run their chain on silence when the channel's source is off (the input channel's mic key).
- The LFO: call `modulate` every 32 frames, add the offset to the target's base value, saturate, send the event;
  send the channel's NOTE_ON to it; params 2 and 3 are the target, drawn and kept by the host.

**Device check, for the Platform lane** (simulator figures don't count SDRAM): with both registered, a chord held
on the synth with a delay and a reverb added (and a second pair on the master): the per-mille meters (E99), and
`ppi` staying 0800. Expected from the simulator: 16 and 48 ‰ settled, plus the SDRAM bursts (each sub-block 33
words of the delay's and about 160 of the reverb's).

## E108: The shared voice: envelope and play mode for every synth (in progress, voice lane)

## E109: A module's audio code from SDRAM, through the instruction cache (2026-12-02, platform lane)

**Question.** L1 code had 4.3 KB free (28,464 of about 32 KB) with M5's modules asking for several KB each (the
samplers 6.5 KB alone). E95 put code off the audio path in SDRAM behind the 16 KB instruction cache. Does audio code
there cost more, with the main loop's drawing code passing through the same cache between blocks?
**Method.** jimos-os from RAM, sub with the EQ on its page, the same chord, the per-module meters (ADR 0008) over 10 s
windows: the EQ library's code in L1, then in `.text_sdram` (a temporary op1.ld line), then sub's too, with six
notes and help's animated icons drawing.
**Results.**

| Build | sub | EQ | audio, all |
|---|---|---|---|
| both in L1, 3 notes | 50 | 140 | 273 |
| EQ in SDRAM, 3 notes | 50 | 140 | 273 |
| sub and EQ in SDRAM, 6 notes, help drawing | 85 (6 notes) | 142 | 309 |

0 late blocks throughout. No measurable cost: the cache keeps the hot audio code resident; at most 1.4% with help
redrawing at 30 frames a second.
**Decision.** Optional modules' code goes in `.text_sdram` (op1.ld lists them: eq, drive, drumsynth, sine; each new
one joins); L1 keeps the core's audio path and the default engines (sub, tape). L1 code 28,464 -> 23,320 bytes.
AGENTS.md rule 6 says so. **To watch:** a session whose modules' audio code together outgrows 16 KB of cache; to be
measured when the M5 lanes' modules are in.
**Question.** Can one library give every synth the stock OP-1's T2 (an ADSR, poly/mono/legato/unison, glide, bend;
guide v2.2 pp. 8-9, 45) inside its own `process`, for at most +3 % on sub with the pitch moving? Plan:
docs/plans/m5-voice.md; contract: ADR 0009 (`JIM_FLAG_VOICE`, `JIM_EVENT_VOICE`/`BEND`/`STOP`).

**Built.** `jim/dsp/voice.h` (allocation, envelope from generated knob tables, a 16-note stack, unison of four, one
pole glide, smoothed bend; the tick inline), `jim/dsp/pitch.h` (`jim_pitch_increment`, 1/256 semitone, for the
Sampler lane too), and sub and sine on it with eight voices. Tests: `test_voice` (every pitch against the 64-bit
definition and within 0.1 cent of equal temperament; the interpolation against a 64-bit floor; measured envelope
times against the shown ones; each play mode's rules), engines' goldens and block-size invariance per play mode.

**Cost** (simulator, `bench_engine` and `bench_voice`; cycles a sample a voice, main's in brackets):

| | now | main |
|---|---|---|
| sub, 8 held (decaying) | 155.4 | 151.6 |
| sub, 8 at full sustain | 154.5 | |
| sub, 8 gliding all the time | 160.3 (+3.2 % over held) | |
| sub, unison (4 voices) | 158.3 | 153.6 (4 held) |
| sine, 8 at full sustain | 23.9 | 16.2 |

- A steady voice's tick is 82 cycles, a gliding one's about 200 (`bench_voice`); a note-on in the library 1,070.
- Sine pays most: it had no control rate before, and the tick is half its cost at sustain.
- Sub's norms (a 32-bit division each, about 190 cycles) are remade only when an increment has moved 1/64. Without
  that, glide cost +6.8 %.
- `jim_blep_norm_for` finds its shift by halving: 296 cycles from 343, bit-identical.

**L1** (jimos-os, against main): code +568 bytes (voice.c at -O2: at -O3 it was +7 KB, loops over the eight voices
unrolled), read-only data +184 bytes. The knob tables (1.5 KB) went to SDRAM (`.sdram_rodata`): in L1 they
overflowed bank B by 1,280 bytes. The pitch fraction is two 16-entry tables, not one of 256.

**Sound.** Rendered and read with `audio_stats.py` against main's: sub's chords match for 2 s within about 1 dB,
then 8 voices instead of 16 (about 3 dB lower). A zero-crossing pitch track of `mono-glide` on sine shows the
100 ms glide, the return to a held note and the jump with glide off; `bend` reaches +2, -2, then +12 semitones.

**The T2 page** (`core/os/src/voice_page.c`, `test_voice_page`): the envelope's curve in the four encoders'
colours with its four values ("4.8 ms", "2.4 s", "70%", "1.7 s"), and with shift held the play mode large with
glide, unison and bend range. It is drawn and tested on its own; the shell's hooks (keeping the bank per sound,
sending it, T2, shift + left/right for bend) are the Platform lane's. Device check once they are in: `jimos do
"press t2; turn enc4 -20; down c4; wait 300; up c4"`, then the screenshot shows the release shorter, and the log
shows no late blocks.

## E110: M5 on the unit: every module in one image, the host hooks running (2026-12-03, platform lane)

**Question.** With all of M5's modules linked into jimos-os (ADR 0009, c8ccd0a: the mixer, recorder and metronome
put at start, the drum source, the catalogue's effects, sequencers, the library and the LFO), does the unit run it
from RAM within its budgets, and do the new pages and paths work on the hardware?

**Image.** L1 code 29.3 of 48 KB; `.text_sdram` 146 KB (every optional module's code, E109) and their rodata in
`.sdram_rodata` (L1 bank B has 144 bytes left); L1 data bank A 15.9 of 16 KB with its second half 15.4.

**Run** (`jimos run`, then `jimos do` and screenshots; the room silent, the owner asleep):
- **Idle:** the audio path 125/135 per mille (mean/max), late 0. The tape is 93 (71 before: it now writes eight
  tracks apart), the mixer 9-10, the recorder 3, the metronome 2-3; sub 1, drumsynth 0. All 108.
- **Pages:** T2's voice bank, the mixer (the mixer key's T1), T4's modulators list, the sequencer's list and
  endless's page, the tempo page, album (47 s of room: the recorder took the slow arena less 6 MB) all drew as in
  the simulator's goldens (m5_pages.jss).
- **The click** (tempo page, play): peak 0x3FFE8002, late 0.
- **Endless into sub:** four notes recorded with shift + keys, played from a held c4: sub 69 per mille, the audio
  path 140/207, late 0.
- **The sampler** (chosen in the browser): the mic key's sampling page; a key held 2 s recorded 2.00 s from the
  mic (silence: the room). With the loop on, **eight voices: 161 per mille** (the simulator's 52-55 plus E87's
  ~17 a stream from SDRAM predicted ~190), the audio path 277/301, late 0.
- **A trap, not a bug:** the first sampling stopped at 0.12 s because endless was still on for the synth channel:
  the held key went to endless, whose 1/16 notes (0.125 s at 120 BPM) started and ended the recording. With a
  sequencer on, the keyboard plays it, everywhere (ADR 0009).

**Watch.** One late block during the first sampling, with a 7 ms draw; the sampler's page draws in up to 10 ms
(7.9 ms of scene), the heaviest page yet: its waveform, 300 one-column fills drawn again on every strip the shell
draws. `jim_canvas_rows` (jim/gfx.h) lets a module skip them on strips that can't show them (the sampler, the drum
sampler, the recorder): with eight voices sounding the scene is 4.6 ms and the frame 7.8 ms (7.9 and 10.4 before),
the pixels the same (test_os_tiles, the goldens). The log's per-place CPU line named the new units with
garbage (os_main.c's names had five entries): fixed.

**A glitch on insert, found and fixed.** Adding the delay made the audio path take 3504 per mille of one block and
two blocks late. Its 345 KB line was zeroed by one memory DMA (jim_hal_clear), and since E103 memory DMA has SDRAM
before the core, so the audio interrupt's instruction fetches from SDRAM (the modules' code, E109) waited for the whole
clear. Choosing the sampler (1 MB) had made the first late block above. jim_hal_clear now clears SDRAM in 8 KB
pieces (about 80 us of the bus each; the same register writes, repeated). After it: the delay added late 0, max 180;
the reverb added late 0.

**E107's device check.** The delay 17-22 per mille on the unit (the simulator's 16 plus its bursts). The reverb 100
with a chord held (the simulator's 48: its bursts from SDRAM are the other half), 144 while its glides settle after
the insert. Both states in fast memory (the log now says where each state went: "(state fast)").

**Not yet on the unit:** the library (an empty store: nothing to browse), the LFO moving a parameter, the mixer's
levels moved, a recording on album, the voice bank turned (E108's check).

**Release checks for SOUND12** (08ca8f2, 2026-12-03): `check.sh --device` passes; from RAM, the hang test ("no
clean restart: hung"), the NMI test (NMIs counted, then a restart), the crash test ("misaligned data access") and
the stall test ("the audio stopped for 2 s") each brought the unit back into the installed image, which reported
them; the burst test showed `amgctl 01F2 ppi 00080800` on every line from 10 s to 30 s (the picture not watched:
the owner was asleep). `build/release/SOUND12.OP1`, package sha256 42ddcf0f...d82205, gate passed. Not flashed:
that waits for the owner (COM held, the restart request, then 1).

## E111: The M5 polish on the unit (2026-12-03, platform lane)

From RAM (fe18e0e): the octave shown big in the middle when right is pressed; play from the synth page started the
tape and the click with it (peak 0x3FFE8002, the audio path 141/151 per mille, late 0); the tape's record meter moves
with a held note on its page (and stays empty with the mic on in a silent room: below -48 dB). The other items (the
sequencer key, the sound keys, stacked modulators, the browser's blue and green, endless's edit bar, the library's
waveform) are the shell's and the modules' drawing, checked in the simulator's sessions.

**Release checks for SOUND13** (3b6aa78, 2026-12-03, the M5 polish): `check.sh --device` passes; from RAM the hang,
NMI, crash and stall tests each came back into the installed image (SOUND12), which reported them; the burst test's
22 lines all `amgctl 01F2 ppi 00080800` (the picture not watched: the owner asleep). `build/release/SOUND13.OP1`,
gate passed. Not flashed: that waits for the owner.

## E112: The NAND, read only: the driver in op1emu, then the unit (2026-12-03, platform lane; M6 stage 4)

**The driver** (`platform/op1/src/nand_read.c`, SAFETY.md S3's read-only NAND code): reset, READ ID, READ STATUS and
page reads, every byte through the controller's core path (HRM rev 1.2 p. 20-9: NFC_DATA_RD, RD_RDY, NFC_READ), no
DMA, NFC_CTL never written; any command outside FF, 90, 00, 30, 70 refused before it reaches the chip.

**In op1emu** (`jimos-emu-nandread`, booted from the emulated NAND by the boot ROM and TE-BOOT:
`OP1EMU_PANEL=a OP1EMU_CODEC_READ= scripts/emu-e6.sh --boot-rom <image>`; without a panel variant the panel script
stops and no frame comes, which had made E6's own hello look broken): ID 2C DC 90 95 56 (op1emu's model), status C0;
block 4's first 16 pages FNV-1a 327DF6EF, **the same as the emulated NAND file read on the host**; blocks 4-131: 2
with data (the image), 126 erased, none marked. The NAND trace: 478 page reads (00/30), one status, ID and reset, and
no program or erase. A first classification counted the image's blocks as bad: their spare holds TE-BOOT's ECC
words, block 5's first byte 00; a mark now counts only on a block whose data is empty.

**On the unit** (`jimos-os-nandread` from RAM over the installed SOUND13; read only):
- READ ID: **2C AC 90 15 56**: Micron MT29F4G08ABBDA exactly (datasheet READ ID tables); byte 4 bit 7 clear: the
  internal ECC off. Status E0 (ready; WP# high: not write-protected). The controller's timing NFC_CTL 0x0021, as
  TE-BOOT left it.
- Block 4: first bytes 06 50 50 AD, pages 0-15 FNV-1a **6030CE90, the same as SOUND13's image** computed on the host
  from the package: the driver reads the real chip byte for byte.
- Blocks 4-131: 3 with data (4, 5, 6: SOUND13's 303,200 bytes), 125 erased, **none marked bad**: region A (blocks
  80-131) is erased and clean on this unit. The survey took 0.29 s; nothing crashed; nothing was written (the driver
  can't).

## E113: The NAND write path in op1emu, and TE-BOOT installing over it (2026-12-03, platform lane; M6 stage 2)

`platform/op1/src/nand_write.c`: erase (60h/D0h) and program (80h/10h) through the controller's core path, only for
blocks 80-131, refusing a block with a bad-block mark (spare byte 0 of page 0, byte 63 of pages 0-1) and a spare that
would write the mark bytes; the status's FAIL bit checked. `scripts/emu-nand-write.sh` boots `jimos-emu-nandwrite`
from an emulated NAND laid out as a unit's (TE-BOOT, the image at block 4, YAFFS2 from 132), writable:
- REFUSE, ERASE, PROGRAM (block 80's 64 pages, BCH parity in the spare, read back and every chunk clean), AGAIN,
  LAST (block 131's last page): all OK on screen.
- The NAND before and after, data and spare: only block 131 changed (block 80 ends erased, as it began); **nothing
  outside 80-131**.
- Then TE-BOOT's own installer installed SOUND13 over that NAND: returned 1; the gate's NAND check holds (blocks 0-3
  unchanged, the image in 3 blocks from block 4, the rest to 131 erased, JimOS's written block included).

op1emu doesn't model timing, failures, bit errors, the NOP limit or real bad blocks: on a unit the first write waits
for the owner (SAFETY.md S3: the driver is linked only into emulator images until then).

## E114: The store's snapshots on the NAND, in op1emu (2026-12-03, platform lane; M6 stage 3)

`platform/op1/src/nand_store.c` (the owner's choice: snapshots of the RAM store, two areas of 26 blocks, the header
last; docs/plans/m6-storage.md). `jimos-emu-nandstore` through `scripts/emu-nand-write.sh`: EMPTY (a fresh region
loads nothing), SAVE (a preset and a 200 KiB sample: snapshot 1), LOAD (the RAM store emptied and loaded: both files
byte for byte), OTHER (a third file: snapshot 2 in the other area, all three back), CUT (a fourth file's save stopped
half way: snapshot 2 loads, without the fourth): all OK. The NAND diff: blocks 80, 106, 107 and 131 changed, nothing
outside 80-131; then TE-BOOT's installer installed SOUND13 over it, blocks 0-3 unchanged.

A first run left the cut save's area with the old header still whole over half-erased blocks (the payload checksum
caught it); a save now erases its area's header block first.

On the unit: wired in os_main.c behind JIM_NAND_STORE (load at start, a step a main-loop pass), defined by no image:
the first unit write waits for the owner.

## E115: The first write on the unit's NAND, and TE-BOOT flashing after it (2026-12-03, platform lane; M6 stage 5)

With the owner awake and approving. `jimos-os-nandfirst` from RAM over SOUND13 (proved in op1emu first: exactly 2
erases and 1 program, no block changed in the end):
- TE-BOOT's blocks 0-3, every page's data and spare: FNV-1a D669CB89 before.
- Block 80: no marks (spare 0 of page 0 and 63 of pages 0-1 all 0xFF); erased: 0; page 0 programmed with a pattern
  and BCH parity: 0; read back: **0 bytes differing, 0 bits corrected**; erased again: 0, and reads all 0xFF.
- Blocks 0-3 after: D669CB89, unchanged.
Then the owner held COM: TE-BOOT's menu; upload mode; SOUND13 copied (S5) and installed by TE-BOOT; it booted from the
installed image (151,360 bytes of code in SDRAM, intact). **Goal B intact after JimOS wrote the NAND.**

## E116: A preset kept across a restart: the store on the unit's NAND (2026-12-03, platform lane; M6 stage 6)

jimos-os with JIM_NAND_STORE (the owner's approval for release images), from RAM: "store: nothing on the NAND yet";
a preset saved in the browser ("sub 01"); 2 s later "saved to the NAND: snapshot 1". The unit restarted (into the
installed SOUND13), the same image run again from RAM: "store: loaded from the NAND", and the browser lists **sub 01**.

**Release checks for SOUND14** (f89e35b, 2026-12-03: the store on the NAND): `check.sh --device` passes; from RAM the
hang, NMI, crash and stall tests each came back into the installed SOUND13, which reported them; the burst test's 20
lines all `amgctl 01F2 ppi 00080800`. `build/release/SOUND14.OP1` (sha256 b7124ed2...5121c1), gate passed.

**SOUND14 flashed** (2026-12-03): copied with S5's procedure (hash identical on the disk), TE-BOOT installed it, the
unit booted it from the NAND (no "ramrun" line): "store: nothing on the NAND yet" (the installer erased blocks
4-131, JimOS's region included, as the plan says), display PPI 00090800, the codec clocked (4410 words in 50 ms).
Then, on the installed SOUND14, the owner saved a preset, switched the unit off and on: the preset was still there
(the owner's report; the unit wasn't on USB to read the log).

## E117: The store's backup and restore over USB (2026-12-03, platform lane; M6 stage 7)

TE-BOOT's installer erases JimOS's region at every firmware update (E116), so the store needs a way out and back.
`jimos backup OUT.jbk` reads the store as one stream (vendor request 9, 64 bytes a request; `store_usb.h` has the
format); `jimos restore IN.jbk` sends each file back (requests 10-12). The CRC-32 is checked over all of each file.
The file is received into the store's free memory and adopted there without a copy, so the main loop never
stalls. Then the core writes it (`jim/store.h`, names checked) and the store's own snapshot saves it (SAFETY.md
S5's amendment, the owner's approval). Tests: `test_store` (round trip into an empty store; refusals: a bad name, no
directory, a wrong CRC, chunks out of order or past the end, too big, the store changed between begin and commit),
`test_jimos_usb.py` (the requests each verb sends, a damaged backup refused before the unit).

**op1emu** (jimos-os booted from the emulated NAND by the boot ROM and TE-BOOT, `OP1EMU_PANEL=a`, E6's script): an
empty store; `jimos restore` of a 65-byte preset and a 100 KB random sample: both accepted, then "saved to the NAND:
snapshot 1" in the image's log and the tool's "saved to the NAND (snapshot 1)"; `jimos backup` then gave a file
byte-identical to the one restored.

**The unit** (jimos-os f6463ab from RAM over the installed SOUND14): `jimos backup` read the store loaded from the
NAND, the owner's preset (`sounds/synth/org.jimos.sub/sub 01.jsnd`, 120 bytes; the backup kept in `local/backups/`,
never committed). `jimos restore` of that backup: accepted, "saved to the NAND: snapshot 2" 11.7 s after start; a
second backup is byte-identical to the first. Then a restart into the installed SOUND14 (no "ramrun" line): "store:
loaded from the NAND", the snapshot the new image wrote. Not yet measured: the rate for a few MB (op1emu restored
100 KB in 0.1 s; E45's 195 KB/s for RAM runs suggests about 17 s for a full 3.25 MB store).

**Release checks for SOUND15** (f6463ab and docs since, 2026-12-03: the backup and restore): `check.sh --device`
passes; from RAM the hang, NMI, crash and stall tests each came back into the installed SOUND14, which reported them
("no clean restart: hung, or power"; NMIs counted then the same; "misaligned data access"; "the audio stopped for
2 s"); the burst test's 20 burst-on lines all `amgctl 01F2 ppi 00080800`. `build/release/SOUND15.OP1` (sha256
4239cb7b...4e139b), gate passed.

**SOUND15 flashed** (2026-12-03): S5's copy (hash identical on the disk), TE-BOOT installed it, the unit booted it from
the NAND: "store: nothing on the NAND yet" (the installer erased region A), PPI 00090800, the codec clocked. Then
`jimos restore` of the backup taken before (the owner's preset, `local/backups/`): "saved to the NAND (snapshot 1)".
The first firmware update with the user's store carried across it.

## E118: TE-BOOT's start over the stock storage area, in op1emu (2026-12-03, platform lane; M7 storage stage 1)

TE-BOOT mounts the YAFFS2 at every start with COM held (`0xf578` -> `0x1d2e`: mount, open `/yaffs2/samsung.dat`,
unmount; read in `local/firmware-analysis/disasm_boot_sdram.txt`). What it does there, in op1emu on the Samsung
panel's path (`OP1EMU_PANEL= OP1EMU_CODEC_READ=97`, `--te-boot`), over three NANDs: erased; a provisioned YAFFS2
(E6's layout, two files); the same with blocks 132-171 overwritten with random data and spare. Each run then
repeated with `--nand-rw` on a copy, compared page by page with the original (runs in
`local/emu-runs/yaffsmount-111556/`).

- **The menu came up over all three**, the damaged area included. No assert, nothing in the emulator's log.
- **TE-BOOT writes at every start: 32 pages** (`80h`, four `85h`, `10h`, `70h` each) into the first free block:
  block 133 over the provisioned area, block 172 over the damaged one, also over the erased NAND. Their spare tags
  carry sequence 0x21, YAFFS2's checkpoint data: **TE-BOOT's YAFFS2 writes a checkpoint at each unmount.**
- Over the damaged area it left blocks 132-171 as they were: not erased, not marked bad. Nothing changed outside
  those 32 pages in any run; blocks 0-131 untouched.

**What it means for a JimOS writer (M7, docs/plans/m7-full-hardware.md):** checkpoints are on, so before its first
write JimOS must invalidate the checkpoint (erase its blocks, as YAFFS2 itself does), or TE's next mount trusts the
old checkpoint and may treat JimOS's blocks as free. The checkpoint's blocks move (the first free block), so the
writer finds them by their tags (sequence 0x21), never by place. A damaged area did not cost TE-BOOT its menu in the
emulator; that the mount's error path halts (`0xffa05a22`) is still unread, and the real unit's layout still
unknown (stage 2).

## E119: The unit's stock storage area, read (2026-12-03, platform lane; M7 storage stage 2)

`jimos-os-nandread` from RAM over the installed SOUND15, `tools/nand_dump.py` (request 13, read only, blocks
132-4095 only; refused below 132, checked in op1emu, where the dump equalled the emulated NAND byte for byte). The
spare bytes of all 253,696 pages in 97 s (2,610 pages/s), and six whole pages. Both in `local/nand/`: they hold the
owner's data, never committed.

**The spare layout, from the unit** (op1emu's assumption, now confirmed):

| Bytes | What |
|---|---|
| 0-3 | 0xFF; byte 0 is the bad-block mark (00h on a retired block) |
| 4-19 | YAFFS2 tags: sequence number, object id, chunk id, bytes in the chunk (little-endian u32 each) |
| 20-31 | the tags' own ECC: a column parity byte (then 3 bytes 0xFF) and two 32-bit line parities |
| 32-63 | the NFC's Hamming ECC of the data: for each 256 bytes, ECC0 then ECC1 (22 bits: P1-P1024 and P1'-P1024', HRM 20-10) as two little-endian 16-bit words, 8 chunks |

The ECC rows: computed from the six pages' data with the HRM's parity definitions (bit n = byte * 8 + bit, LSB
first; Pk over the bits with n & k set, Pk' the others), equal to the stored words on every chunk of every page.

**The blocks (3,964):** 3,137 full, 6 partly written (the allocation heads), 553 erased, **268 retired** (byte 0 00h,
their tags kept: retired after use, sequence numbers around 0x068C5E). Sequence numbers 416,848 to 454,587. The
checkpoint (sequence 0x21) in blocks 766, 790, 791 and 798, written at the SOUND15 install (E118: TE-BOOT writes
one at every start). Each block's page 63 is object 0x10, YAFFS2's block summary.

**What it means:**
- TE's YAFFS2 protects data with 1-bit Hamming per 256 bytes; the chip asks for 4 bits per 528 (datasheet, Error
  Management, Table 21). The 268 retired blocks (6.8%; Opus saw 284 on another unit) are likely the result: a few
  weak bits and the block is retired. A JimOS writer has to produce this same format so TE's code reads it, and the
  spare has no room for JimOS's BCH: protection beyond Hamming would go inside the file's data.
- A JimOS writer must keep: the tags and their ECC, the data Hamming, block summaries (page 63), sequence numbers
  above the highest in use, checkpoint invalidation before the first write, and never touch a retired block.

## E120: JimOS reads the stock filesystem (2026-12-03, platform lane; M7 storage stage 3)

`platform/op1/src/yaffs_read.c`: a YAFFS2 reader written from the format E119 read off the unit (no YAFFS code), read
only, pages through a callback. It mounts by scanning: each block's first spare (retired, free, checkpoint or used,
by sequence number), the used blocks oldest first, each block's summary (page 63) or its pages' tags, then each
object's newest header (type, parent, name, size); a data chunk's newest copy goes in a hash. Reads check each page's
Hamming ECC per 256 bytes (correcting one bit) and the page's tags against the index. `jimos-yaffs` runs it on the
host over an op1emu NAND image; `test_yaffs` covers the Hamming code and a small filesystem (newest copy by sequence
then page, a deleted and a truncated file, a retired block and a checkpoint ignored, a summary with unknown entries,
a corrected bit, a double error refused).

- **op1emu:** TE-BOOT's own installer wrote SOUND15 into an emulated YAFFS2; `jimos-yaffs ... cat /OP1_vdk.ldr`
  equals the package's image byte for byte (summaries, a checkpoint, mkyaffs2's pages without ECC).
- **The unit** (`jimos-os-nandread` from RAM over SOUND15, read only): mounted 3,139 used blocks (553 free, 268
  retired, 4 checkpoint), 336 objects, 170,994 data chunks; `/OP1_vdk.ldr` read back 367,784 bytes, FNV-1a
  7C641485, **equal to SOUND15's image**. Single-bit errors corrected: 2 to 5 a mount, varying from run to run
  (marginal bits, as E119's retired blocks suggest); none uncorrectable.
- **Mounting all at once stalled the audio**: 5.9 s in one main-loop pass, and the stall net restarted the unit into
  SOUND15 after 2 s, as designed. The mount is now steps (`jim_yaffs_begin`/`jim_yaffs_step`: 16 spares, one block's
  summary or one header a pass): 4.9 s spread over the main loop (3.5 s busy), no stall. Summaries and headers read
  only the 256-byte parts they need. Page reads by the core are slow (a 2 KB page about 3 ms; the 367 KB file in
  0.72 s): DMA or the controller's timing is for later.
- **Summaries have gaps.** The first runs listed `/OP1_vdk.ldr` twice: the old stock image (object 379) looked live.
  Its newer headers (truncated, then moved to the deleted directory, named "deleted") were in block 2052, whose
  summary has zeros for pages 0-36: pages written before a remount, unknown to the summary written after it. An
  entry of zeros is now read from the page's tags: 1,594 such entries on the unit. Then one `/OP1_vdk.ldr`, and the
  listing equals the one from the tags alone (E119's dump).
- The unit's root: `/OP1_vdk.ldr`, `/cmel_gamma.dat`, `/content/` (factory sounds and graphics), `/mod/` (Opus's
  plugins and settings), `/user/` (empty of stock tapes and albums).

## E121: JimOS writes the stock filesystem, judged by TE's own code in op1emu (2026-12-03, platform lane; M7 storage stage 4)

`platform/op1/src/yaffs_write.c`: new files and directories and removal, in TE's format, over the reader's index;
erase and program through callbacks. Written from the format read off the unit, not from YAFFS code:
- **Tags ECC** (spare 20-31), fitted to 5,433 tags from the unit's dump (E119): over the 16 tag bytes, a column
  byte of six parities of their XOR (masks 0x55, 0xAA, 0x33, 0xCC, 0x0F, 0xF0), three 0xFF, then the XOR of the
  indices of the odd-parity bytes and the XOR of their 32-bit complements. All 5,433 fit.
- **Headers** as TE's (read from the unit): name zero-padded, mode 0x180 (file) or 0x4180 (directory), times 0,
  a directory's size 0xFFFFFFFF, unset fields 0xFF. A removal as TE's own (block 2052, page 7): one header, parent
  4 (deleted), name "deleted", size 0, the shrink flag in the header (508) and the tags (chunk 0xC0000004).
- **The rules:** TE's checkpoint erased before the first write; only free blocks, erased first, with sequence
  numbers above all; 32 blocks always left free for TE's garbage collection; a file is a header (size 0), its data,
  then a header with its size; a full block gets a summary.

On the host: `jimos-yaffs IMAGE put|mkdir|rm` over a copy of an op1emu NAND (NAND rules enforced: erased pages only,
nothing below 132; `JIMOS_YAFFS_CUT=N` cuts the power after N operations). `test_yaffs`: the tags ECC against two
of the unit's tags, a 71-chunk file across a block (its summary), a directory, removal, a remount reading it all
back, and a power cut after every operation of two files' writing (always mountable; absent, empty or whole).

**TE's code as the judge** (`scripts/emu-yaffs-write.sh`; base: a YAFFS2 TE-BOOT's installer wrote, SOUND15):
- **A:** JimOS removed TE's `/OP1_vdk.ldr`, wrote another image there, `/jimos/` with a 300 KB file and a small one,
  and `/samsung.dat`. TE-BOOT opens `/yaffs2/samsung.dat` at every start (E118): its menu came up **flipped**, as with
  the file present: TE's own YAFFS2 found and opened a file JimOS wrote. (On a unit JimOS writes only under
  `/jimos`: that file changes how TE-BOOT drives the panel.)
- **A2:** JimOS removed `/samsung.dat`: TE-BOOT's menu as over the base: TE honours JimOS's removal.
- **B:** TE-BOOT's start over that NAND erased block 145 (only JimOS's removed `samsung.dat`) and reused block 135
  (the removed `/OP1_vdk.ldr`'s data) for its checkpoint: its garbage collection of dead blocks. Nothing retired,
  nothing else changed; all 5 live entries read the same after.
- **C:** TE-BOOT's installer over it installed SOUND15 (returned 1): `/OP1_vdk.ldr` equals the package's image (TE
  removed JimOS's), and JimOS's files are intact.
- **D:** a power cut after 0-3, 40, 75-77, 148-158 and 400 operations of a 300 KB file's writing: every NAND mounts
  (JimOS) and TE-BOOT's menu comes up as over the base, its `/OP1_vdk.ldr` unchanged; the file is absent (0-2),
  empty (3-154) or whole (155 on), never part.

Not yet: the stock firmware itself reading JimOS's files (op1emu runs it only decrypted); JimOS writing on the unit
(SAFETY.md S3: the driver writes blocks 80-131 only; widening it is the owner's decision, with this as evidence).

## E122: The write driver's guards for the stock storage area (2026-12-03, platform lane; M7 storage stage 5)

The owner approved writing the stock storage area under guards (SAFETY.md S3). `nand_write.c` now also writes
blocks 132-4095, checking by reading the chip before any command:
- **erase** only an unmarked block whose page 0 is erased (free) or a checkpoint's (sequence 0x21);
- **program** only an erased page, spare bytes 0-3 0xFF, a sequence neither erased nor a checkpoint's:
  - page 0 only in a free block;
  - a later page only where page 0 has the same sequence (a block JimOS started).

There a mark is spare byte 0 of page 0 or 1. Byte 63 is TE's last Hamming word (E119), so region A's byte-63 rule
(the boot ROM's mark) would have refused TE's own checkpoint blocks. Region A's rules are unchanged; blocks 0-79 are
never reached.

**Emulator suite** (`scripts/emu-nand-write.sh`, `jimos-emu-nandwrite`, over a YAFFS2 and a made-up checkpoint block
3000): REFUSE, ERASE, PROGRAM, AGAIN, LAST (region A, as before), and:
- **YREFUSE**, all refused:
  - erasing a block holding data (132);
  - programming an erased page of it (another sequence);
  - a free block's page 5 before its page 0;
  - a spare with a mark byte, or with a checkpoint's sequence;
  - erasing block 79.
- **YWRITE**: a free block's pages 0 and 1 programmed and read back. Then refused: page 1 again, page 2 with another
  sequence, and erasing the block (no longer free).
- **YCKPT**: the checkpoint's block erases.

All OK. Changed: blocks 131, 3000 and 4000 only (outside 80-131, only blocks that were free or a checkpoint).
TE-BOOT's installer then installed SOUND15 over it, blocks 0-3 unchanged.

**`jimos-os-yaffsfirst`** (RAM only, never installed): jimos-os-nandread that, once mounted, writes `/jimos/test.txt`
(3,000 bytes) through the guarded driver, or, finding it, checks and removes it. In op1emu (E6's boot-ROM path):
`/jimos` made and the file written in free block 136 (5 pages: two headers, two data, the last header); read back
the same.

## E123: The first write into the stock storage area, on the unit (2026-12-03, platform lane; M7 storage stage 5)

The owner approved and was present (SAFETY.md S3). Before anything was written:
- **A full copy:** every written page of blocks 132-4095, 201,064 pages, 41 minutes over USB, kept in `local/nand/`
  and never committed.
- **The copy checked:** rebuilt as an op1emu NAND image, JimOS's reader mounted it with the unit's numbers (3,139 used,
  553 free, 268 retired, 4 checkpoint; 336 objects), and `/OP1_vdk.ldr` from it equals SOUND15.
- **A rehearsal on that copy:** the same write, then TE-BOOT (COM held, the Samsung path) over it in op1emu. Its menu
  came up, it wrote its checkpoint into free blocks only, and the file read back intact.

Then on the unit, comparing all spare bytes of blocks 132-4095 at each step:
1. **Before:** a fresh copy of the spare bytes. Against E119's, one bit differed (block 1129, page 25, byte 28: the
   tags' ECC). It is a marginal bit read differently, as the 2-5 bits the reader corrects a mount; nothing had written.
2. **`jimos-os-yaffsfirst` from RAM:**
   - TE's checkpoint (blocks 766, 790, 791, 798) was erased.
   - `/jimos` and `/jimos/test.txt` (3,000 bytes) went into block 766 (5 pages, sequence 454,588, one above the
     highest) and read back the same.
   - **Changed: those 4 blocks only.**
3. **TE-BOOT:** the owner held COM; the restart request; TE-BOOT's menu came up (the owner then entered disk mode; no
   file was copied), then a power cycle into SOUND15 ("store: loaded from the NAND": region A intact).
   - **Changed: blocks 790, 791, 798 and 800, now TE's new checkpoint (sequence 0x21), all free before.** Nothing
     else; block 766 untouched.
   - The read-only mount: `/jimos/` in the root, 3,140 used (3,139 + JimOS's), 552 free.
   - One copy of the spare bytes was cut short when the unit restarted into SOUND15 during it. There was no crash
     record and no fault in the log, and it didn't happen again on the second try; the cause is unknown.
4. **`jimos-os-yaffsfirst` again:** `/jimos/test.txt` found, its 3,000 bytes the same after TE-BOOT, then removed as TE
   removes (block 790, sequence 454,589). The lookup afterwards finds nothing.
   - **Changed: TE's new checkpoint erased, block 790 reused.** Nothing else.

`/jimos/` stays (empty). TE-BOOT's own `/OP1_vdk.ldr` read FNV-1a 7C641485 (SOUND15) at every mount.

## E124: JimOS's mark on its pages; TE-BOOT's installer and malformed pages (2026-12-03, platform lane; M7 storage stage 6)

To collect its own garbage, JimOS must be able to erase its dead blocks, and the driver must tell them from TE's by
reading the chip alone.

**The mark.** Every page JimOS's writer produces carries "JIM" in spare bytes 1-3 (byte 0, the bad-block mark,
stays 0xFF; TE's code writes 0xFF there). `scripts/emu-yaffs-write.sh` with marked pages passes as before:
- TE-BOOT opened the marked `/samsung.dat` and honoured its removal;
- TE's garbage collection erased a marked dead block;
- its installer worked over marked blocks;
- every one of 20 power cuts was fine.

348 marked pages. In the image after TE's installer (test C, 367 KB written by TE) no block mixed TE's pages with
JimOS's: TE never appends to a block JimOS started.

**The driver** (`nand_write.c`):
- programming in the stock area requires the mark;
- a used block may be erased only if every written page in it carries the mark (a block JimOS wrote whole);
- the suite's YMIXED: a block with one marked and one unmarked page is refused.

**TE-BOOT's installer hangs over a malformed page.** The suite's first hand-made mixed block (crude spares) made
TE-BOOT's installer never return, twice, within 30 s. With that block erased, it returned 1. One page at a time on
fresh copies of that NAND:
- **Hangs:** tags for object 0 chunk 0, with a wrong (all-zero) tags ECC and data (0x55) its all-zero Hamming ECC
  doesn't match. The same with or without JimOS's mark; on one page or two.
- **Passes:** each fault alone (a well-formed object-0 page; a wrong tags ECC with data matching its ECC; a
  well-formed tags ECC with data not matching), a well-formed page of another object, and E118's 40 random blocks.

So the installer, the recovery path, can be stopped by one bad page. A power cut can't make such a page from
JimOS's writes: programming only clears bits, and JimOS never writes object 0 or chunk 0. A bug could, so the driver
now programs only well-formed pages:
- object id from 0x10, chunk id not 0;
- the tags' ECC (spare 20-31) and the data's Hamming ECC (spare 32-63), recomputed by the driver itself.

The suite's YREFUSE now also tries a wrong tags ECC, a wrong data ECC and object 0: all refused. The fixture is
well-formed; all nine checks OK, and the installer returned 1 over the result, blocks 0-3 unchanged.

The two blocks the unit's first write left (E123: 766, `/jimos`'s header; 790, the removal) carry no mark: JimOS will
never erase them; TE's garbage collection may.

## E125: JimOS's garbage collection in the stock area (2026-12-03, platform lane; M7 storage stage 6)

`jim_yaffs_collect` (yaffs_write.c), a block a call:
1. The next used block's 64 spares are read. A block with any page not carrying JimOS's mark is left (TE's).
2. **The liveness rule** (`jim_yaffs_block_dead`, from the reader's index):
   - live: an object's newest header if the object is live; a deleted object's newest header while other pages of
     that object remain elsewhere (else the removal could be lost and the file come back); a live file's newest
     copy of a chunk within its size;
   - dead: everything else.
3. The block is erased (the driver re-checks the mark on every page) only if nothing in it is live; its pages are
   then forgotten.

Each object counts its pages on the chip, every copy, and an object hash makes the counting cheap during a mount.

- **`test_yaffs` (test_collect):**
  - A 70-chunk file over two blocks, then a session writing another file and removing the first, then that
    file's removal: collection erases the first file's two blocks; later the third block, once the first file's
    removal is no longer needed; then the last removal's block.
  - A remount finds neither file; TE's file and block are untouched.
  - A block holding a removed file and a live one is kept.
- **TE's judge** (`scripts/emu-yaffs-write.sh`, A2 now collects after removing `/samsung.dat`): 2 blocks erased (the
  file's, and the block of its removal); the sample read back the same. Then:
  - TE-BOOT's menu was the base's;
  - TE's start erased nothing more (its checkpoint in a free block), and every live file read the same;
  - its installer worked over the result;
  - 20 power cuts as before.

## E126: The store kept in the stock storage area (2026-12-03, platform lane; M7 storage stage 7)

`yaffs_store.c` saves the RAM store as one file, `/jimos/store`, in TE's YAFFS2. The file: a 32-byte header (magic
"JYS1", sizes, FNV-1a of each part), the file table, the used memory.
- **Saving:** after 2 s of quiet, a page per main-loop pass. A new copy is written whole before the old one is
  removed (duplicate names allowed; the newest valid one wins), then a sweep of JimOS's garbage. A change during a
  save abandons it, and the partial copy is removed.
- **At start:** region A loads as before. The mount then runs in steps (the store meanwhile in RAM), and the newest
  valid snapshot is loaded file by file: read into the store's free memory and adopted there, in data order (no copy
  when the store is empty).
  - A file saved since start is kept, and the merged store is saved.
  - A write during the load (over the staging) restarts the load.
  - No snapshot: what region A loaded is saved there (the migration), then region A is retired, a block a step and
    only if it holds a snapshot.
- **Fallback:** if the mount fails, region A stays in use as before.
- **The USB status** (`jimos restore`) reports the stock area's saves.
- **Memory:** 4 MB of `.slow` for the index.

The writer gained a step-wise create (first header, chunks, last header) and removal by object id.

- **`test_yaffs_store`** (a NAND in memory), all pass:
  - the migration, region A retired;
  - a reboot loading both files;
  - a change and a removal saved, the old snapshot removed and collected;
  - a write while mounting, and a write while loading: both kept, the merged store saved;
  - a power cut mid-save: the previous snapshot loads;
  - a change mid-save: abandoned, the next save whole, one snapshot left.
- **`scripts/emu-store-yaffs.sh`** (op1emu; TE-BOOT's own installer installing a package of this jimos-os; the boot
  ROM booting it from a writable NAND):
  1. `jimos restore` of a preset and a 300 KB sample: saved to the stock area (snapshot 1 the empty migration,
     snapshot 2 the restore).
  2. A new boot loaded both files from the stock area; `jimos backup` equals the backup restored.
  3. TE-BOOT's installer installed the package again (a firmware update: blocks 4-131, region A with them, erased).
  4. After it: both files still load from the stock area; the backup still equals. **The store outlives a
     firmware update.**

Script lessons: each emulator run needs its own directory (the installer's `otp.bin`, with no key, kept the next boot
in TE-BOOT's menu), and each emulator must be stopped before the next one opens the same NAND.

**On the unit** (jimos-os d8ee31e from RAM over the installed SOUND15, 2026-12-03). First a backup of the store
(`sub 01`, `local/backups/`). Then:
1. The stock area mounted in 4.7 s (555 free blocks). No snapshot was there, so the store region A had loaded was
   saved as `/jimos/store` (snapshot 1), and region A was retired.
2. After a restart, SOUND15 (which knows only region A) found nothing there, as designed. jimos-os from RAM again:
   "files loaded 1", and a backup equals the one taken before the move.

The log's "saved to the NAND: snapshot 0" after the retirement was region A's logger seeing its sequence reset: it now
speaks only when region A is in use.

**Release checks for SOUND16** (287063a, 2026-12-03: the store in the stock area). `check.sh --device` passes. From
RAM, each read from the installed SOUND15's boot after it:
- hang test: "no clean restart: hung, or power";
- NMI test: its NMIs counted, then the same;
- crash test: "misaligned data access";
- stall test: "the audio stopped for 2 s".

The burst test: 20 burst-on lines, all `amgctl 01F2 ppi 00080800`. `build/release/SOUND16.OP1` (sha256
fa2fdb42...5111c6), gate passed.

**SOUND16 flashed** (2026-12-03): S5's copy (hash identical), TE-BOOT installed it, and the owner switched the unit
on. It booted from the NAND (no "ramrun" line).
- "store: nothing on the NAND yet": the installer erased region A, as every install does.
- The stock area mounted in 4.6 s (547 free blocks): "files loaded 1", `sub 01`.
- A backup equals the one taken before the move.

**The first firmware update the user's store came through by itself, with no backup and restore.** (The "mounted" line
is logged twice, once loading and once ready: cosmetic.)

## E127: The fast mount: only JimOS's blocks, trusted by TE's fingerprint (2026-12-03, platform lane; M7 storage)

The store's mount took 4.7-5.1 s at every start (E126), nearly all of it on TE's 3,000-odd blocks, which the store
never needs.
- **Block classification reads 8 spare bytes, not 64:** the bad-block mark, JimOS's mark and the sequence number.
- **The fast mount** (`jimos_only`) then scans only blocks carrying JimOS's mark.
- **TE's fingerprint:** each snapshot records the newest sequence number among the unmarked blocks (`te_max_sequence`)
  and the highest object id. At start the snapshot is trusted only if TE's newest sequence is unchanged. If TE-BOOT
  wrote meanwhile (an install, its garbage collection, a block retired), it differs, and the store mounts in full.
  New object ids stay above TE's, so they never collide.
- **No snapshot found the fast way:** a full mount.
- **After a full mount:** the store saves once, to record the fingerprint, and `/jimos`'s header is rewritten into a
  marked block (`jim_yaffs_touch`). On the unit it was still in block 766 from E123.

- **`test_yaffs_store`:**
  - a restart after the migration mounts fast and loads everything;
  - a block of TE's written since (unmarked, newer) forces a full mount, nothing lost, one save;
  - the next start is fast again.
- **The unit** (from RAM over SOUND16):
  - first run: a full mount (`/jimos` unmarked, and SOUND16's snapshot records no fingerprint), ready at 5,126 ms,
    then a save;
  - second run: **the fast mount, ready at 331 ms**, `sub 01` loaded, nothing saved;
  - the installed SOUND16 then loaded the new snapshot as before (the format is unchanged: SOUND16 ignores header
    bytes 24-31).
- **op1emu** (`scripts/emu-store-yaffs.sh`, now checking the mount's kind): boot 2 mounts fast; after TE-BOOT's
  installer, boot 4 mounts in full (the fingerprint changed); the files load either way.

The start-up log said "mounted (fast)" for boot 4: it was printed when loading began, before the snapshot's check
turned the mount into a full one. It is now printed when the store is ready.

## E128: USB MIDI, in op1emu (2026-12-03, platform lane; M7 the whole hardware)

- **The core:** `jim_os_midi` plays note on and off from outside as the keyboard plays (the instrument chosen
  last, through its note effect while on), at the velocity sent.
  - Velocity 0 is a note off; control 123 (all notes off) stops them; standby releases them.
  - `jim_os_midi_out` queues the keyboard's notes for outside (channel 1).
  - The simulator's `midi S D1 D2` and `expect midi out`; `tests/ui/midi.jss` passes.
- **The platform:** `usb.c` gains a USB MIDI 1.0 function beside the vendor interface, opt-in
  (`jim_op1_usb_midi`, called by jimos-os only):
  - interface 1 audio control, interface 2 MIDI streaming, an embedded and an external jack each way;
  - bulk endpoint 1 OUT and IN, 64-byte packets, double-buffered in the 128-byte FIFOs (HRM Table 26-1);
  - a 110-byte configuration, sent in two packets.

  The main loop unpacks the host's USB-MIDI event packets and sends the keyboard's when the IN FIFO is free. The log
  says when the host configures MIDI, and counts messages every 10 s.
- **A lesson from the hardware reference:** an endpoint must be activated in `USB_GLOBAL_CTL` (EP1_TX_ENA bit 1,
  EP1_RX_ENA bit 8) before its CSR and FIFO writes are committed (HRM 26-96). Without it nothing moved.
- **`scripts/emu-midi.sh`** (jimos-os booted by the boot ROM; USB/IP; `tools/usbip_read.py` gained standard, bulk-out
  and bulk-in transfers):
  1. The configuration: the vendor interface, audio control, MIDI streaming. SET_CONFIGURATION, then the key C4
     played through the developer commands: endpoint 1 IN gave `09 90 3c 64`, `08 80 3c 00`.
  2. A note to endpoint 1 OUT (`09 90 45 7f`): the image's own audio report, peak `00000000` before, `11D58EA4` after.
- **op1emu's limits:** a bulk IN transfer completes only at its full requested length (the test reads one 4-byte
  event at a time); its WAV capture stayed silent here, so the image's report judged it; and it takes one USB/IP
  client at a time (the test reads the log on its own connection).
- **Script lesson:** under `set -o pipefail`, `... | grep -q` fails when grep closes the pipe early (SIGPIPE). Both
  emulator scripts now read the log whole before searching it.

**The unit** (`jimos-os-miditest` from RAM over SOUND16: jimos-os that restarts itself into the installed image after
4 minutes, in case the Mac's MIDI driver kept the developer commands out, with no one there to switch it off).
- macOS listed **"JimOS 0.1.0"** as a MIDI source and destination, and configured it 0.23 s after start. The
  developer commands (`jimos log`, `jimos do`) kept working beside the Mac's MIDI driver.
- A CoreMIDI probe (Swift, kept in /tmp: it isn't a repository tool) sent A4 on and off: the unit counted 2 received,
  and its audio peak showed the note.
- The key C4 played through `jimos do` reached CoreMIDI as `90 3c 64` and `80 3c 00` (MIDI 1.0 voice messages in
  CoreMIDI's universal packets, `0x20903c64`).
- At 4 minutes it restarted into SOUND16, as planned; the MIDI device left the Mac's list.

**Release checks for SOUND17** (2026-12-03: the fast mount E127, USB MIDI E128, motion for modules). `check.sh
--device` passes. From RAM, each read from the installed SOUND16's boot after it:
- hang test: "no clean restart: hung, or power";
- NMI test: its NMIs counted, then the same;
- crash test: "misaligned data access";
- stall test: "the audio stopped for 2 s", after a fix to the test.

**The stall test's fix.** It first ran 140 s without stopping anything. Its trigger, `now >= 5 s && heard_at < 5 s`,
needed a main-loop pass after 5 s with no new audio block since one before 5 s; with this build's busier loop every
pass saw a new block. It now masks the audio interrupt once at 5 s. The net itself was never at fault: it then fired
as before.

The burst test: 20 burst-on lines, all `amgctl 01F2 ppi 00080800`. `build/release/SOUND17.OP1` (sha256
7fc5da06...7411fd), gate passed. Not flashed yet: that waits for the owner (COM).

**SOUND17 flashed** (2026-12-03): S5's copy (hash identical), TE-BOOT installed it.
- **The first start**, from the NAND: the installer's writes changed TE's fingerprint, so the store mounted in full
  (5.1 s), loaded `sub 01` and saved once to record the new state. The host configured MIDI 0.23 s after start, and
  macOS listed "JimOS 0.1.0".
- **The next start** (a restart, no COM): the fast mount, ready at 396 ms, `sub 01` loaded.

## E129: The album saved as it records (2026-12-03, platform lane; M7, ADR 0010)

The owner: option B, "that's what the user would expect". Built:
- **`jim/hal.h` streaming** (`jim_hal_store_stream_begin`, `_stream`, `_stream_end`): a file written as it grows, its
  header last; one at a time; each call short.
  - On the unit it goes to `/jimos/files/<path>` in the stock area (`yaffs_store.c`): full chunks as they fill (two
    a pass at most); at the end the rest, the first chunk again with the real header (the newer copy wins), the last
    header with the size, then the older copies removed and any copy in the RAM store dropped.
  - Garbage collection pauses while a stream is open (its pages look dead until the size is written).
  - The simulator writes `PATH.writing` and renames it.
- **Reads:** big files are read in pieces, a few pages a call. A read can answer -2, "storage not ready yet", while
  the stock area mounts at start. Without it the album's read-back gave up before the mount was done.
- **The recorder:** `bulk_recording` (ABI 6 amendment), the bytes recorded so far. The album streams them as they
  grow, ends after stop, and reads the recording back at start 8 KB a pass (an 80 s album read at once would have
  stalled the audio for 20 s and tripped E116's net). Without streaming it writes the file whole, as before.
- **The index's memory:** the store's mounts no longer index data chunks in blocks without JimOS's mark
  (`skip_te_data`; headers still read, for the highest object id); the writer marks the blocks it starts.
  - The index went from 4 MB to 1.5 MB. The 4 MB had come out of the slow arena the recorder shares: the album held
    only 23 s.
  - The survey image keeps indexing everything (it reads TE's files).

- **`test_yaffs_store` (test_big):** a 300 KB file grown 1 KB a pass reads back exact, header included. It outlives a
  restart, a second one replaces it, and a power cut 20 flash operations into a third leaves the second whole.
- **`scripts/emu-album.sh`** (op1emu; TE-BOOT's installer installing this jimos-os):
  - COM, T1, about 45 s, T3: "recording saved";
  - a new boot: "recording read back: 1687552 frames" (38 s, 6.75 MB: past the RAM store's 6 MB, which the old way
    couldn't save).
- **`scripts/emu-store-yaffs.sh`** passes as before.

**The unit** (jimos-os beefec0 from RAM over SOUND17):
- COM, T1, 45 s, T3 through `jimos do`: "album: recording saved" at 39.6 s. The recorder's memory filled at 38 s, so
  it stopped itself, and the save ended right after.
- After a restart, the same image from RAM again: the fast mount (ready at 749 ms, 494 free blocks: the recording
  took 53); then "recording read back: frames 1687552" (38 s, 6.75 MB) at 11.7 s, read in the background, the audio
  running throughout.

**Release checks for SOUND18** (2026-12-03: the album saved as it records, the library's sample sizes). `check.sh
--device` passes. From RAM, each read from the installed SOUND17's boot after it:
- hang test: "no clean restart: hung, or power";
- NMI test: the same;
- crash test: "misaligned data access";
- stall test: "the audio stopped for 2 s".

The burst test: 20 burst-on lines, all `amgctl 01F2 ppi 00080800`. `build/release/SOUND18.OP1` (sha256
5919fb7b...1c3a72), gate passed.

**SOUND18 flashed** (2026-12-03): S5's copy (hash identical), TE-BOOT installed it, and it booted from the NAND.
- After the install, the full mount once (5.4 s), the store's 2 files loaded, and a save to record the new state.
- MIDI configured by the host at 0.23 s.
- The album's 38 s recording, made from RAM before, read back at 18.4 s, in the background.

**Full-length album sides** (the owner: "yes extend"):
- **The recorder's memory is a ring** (`config.album`, an ABI 6 amendment; `bulk_wanted`), so a recording runs to a
  side: 6 minutes, `JIM_RECORDER_MAX_FRAMES`.
  - Recording: the host pushes the audio from the ring to storage as it grows (the streaming calls became "push": the
    platform takes what it can, copying it, and keeps the first chunk itself for the header). The recorder never
    records more than a ring past what was saved.
  - Playback: the host reads the recording into the ring ahead of the playhead. The recorder plays only what the ring
    holds; otherwise it holds the playhead, silent.
  - Recording and playback carry on across the ring's end within a block.
  - The overview spans the side, and is saved beside the recording (`album/recording.state`) and loaded at start;
    older recordings without it use their WAV header's length.
  - The album's state lives in SDRAM: in L1 it overflowed bank A2 by 4 bytes.
- **Storage full:** the stream stops two blocks above the writer's reserve, so the end can still close the file. The
  recording is kept as far as it was saved, and the recorder is trimmed to it.
- **Tests:**
  - `tests/ui/album_long.jss`: 2 minutes through the simulator's 95 s ring, a note at the start, heard on playback:
    read back from storage.
  - `test_yaffs_store`: a flash failure mid-stream: the end fails cleanly and the old recording stays.
  - op1emu (`scripts/emu-album.sh`): 2 minutes of wall time were over 6 emulated, so the recording ran to a full side:
    "recording read back: frames 15876000" (360 s, 63.5 MB) after a reboot, through the unit image's ~38 s ring.

**The album's playback feed on the unit.** The first merged build fed the ring 8 KB (4 pages, ~12 ms) a pass until it
was full around the playhead, even stopped: main-loop passes of 12-30 ms ("tick" in the log), a visible stutter.
- Now it reads one page a pass (~3 ms), four only when less than 1 s is ahead of the playhead.
- On the unit (from RAM), the longest pass is 0.63 ms at rest and while playing the album, and no audio block is late.
- A 30 ms pass remains in the first 10 s after start (the start's loading), to look at.

## E130: The owner's laundry list, built by three parallel lanes (2026-12-03; merged by the platform lane)

The owner asked for parallel agents. Three worktrees, each its own branch, simulator only; merged into main after
each had passed `check.sh --device` on its own, then together: 33 sessions, the device checks.
- **Shell lane** (core/os, core/ui):
  - modulators work like effects (one shared page and list code; an empty state prompting shift + 4);
  - "add new" splits the list into two columns (the sound browser's widget); the browser's blue and green no longer
    scroll;
  - shared kit pieces (`jim_ui_confirm`, `jim_ui_scroll`, the hint constructors);
  - the input-source pop-up with icons (`jim_ui_big_choice`); octave -3 to +3;
  - a white click turns an effect or modulator off and on (`jim_os_set_off`, kept apart from the guard's bypass; off
    costs nothing);
  - the sequencer key goes to the sequencer visited last from tape or mixer;
  - a CPU bar by the battery (yellow from 60%, red from 80%);
  - the multitracks list on shift + tape (erasing a track is a row of it);
  - help updated throughout.
- **Tape lane:**
  - a count-in (a green click, one bar on the clock's beats, clicking);
  - the loop drawn dimmed when off; the record level in dB by the meter;
  - stop runs down like a vinyl deck (0.74 s from full speed, pitch falling; stop again halts at once);
  - speed in semitones (+-12; shift jumps by intervals).
  - A new `bench_tape`: no measurable change on the audio path (Blackfin simulator).
- **Sequencer lane:**
  - endless chords (keys together on one step, the step moving when all are up, up to 4 notes);
  - rec held + a key samples (the synth sampler: its one recording; the drum sampler: into that key's part alone).
- **After merging:**
  - a help index in one session, moved by the tape's new line;
  - sounds hold up to 1 KB of module state and 4 KB a file (128 steps of 4-note chords need 641 bytes);
  - the samplers' gain on their sampling page now sets the host's input gain (the codec first).
- **Left open from their reports:**
  - an effect's off state and the modulators' order aren't saved in sounds;
  - rec + key works only on the sampler's own page, and rec can stick when released on another module's page (the
    host should send a key's release to whoever got its press);
  - the tape's bars still assume 120 BPM.
- **Not yet seen on the unit** but for start-up, the store and the album: the CPU bar, the pop-up, white click off.

## E131: SOUND19; rec + a key records the tape; sounds keep modulators; the setup kept across restarts (2026-12-04)

- **SOUND19** (17a9c392…): installed from TE-BOOT's disk (S5), the copy's sha256 checked. Its first boot mounted the
  store whole (5.5 s, after the installer), then fast again (0.64-0.77 s); files and the 38 s album intact. The safety
  nets were run against the installed SOUND19 rather than before it (the owner was already at TE-BOOT): hang ("no
  clean restart: hung"), NMI (2, then the hang restart, as before), crash ("misaligned data access"), stall ("the audio
  stopped for 2 s"). The burst test needs the power switch on: in standby the panel's video is off (`ppi 00000800`,
  DMA not running), so its first run proved nothing; with the switch on, 20 of 20 lines `amgctl 01F2 ppi 00080800`.
- **Rec + a key** (the owner: "if I'm holding rec, then I press a note that should start recording and carry on
  recording"): the tape records from that note until stop, from any page, without the count-in (9906ace). The
  samplers' rec + key (E130) was a misreading and is gone.
- **Sounds keep their modulators** (e0fde10): MODU chunks with their targets, and the player's off for effects and
  modulators; older files read as before. The shell's modulator targets now follow chain changes (they read the
  main loop's copy of the routes).
- **The setup kept across restarts** (`core/os/src/live.c`; the owner: yes, and no presets for sequences): sounds 1-8
  of both channels and the one in play, each channel's note effect (the pattern) and whether it is on, and the clock,
  in `live/setup`. Checked every 2 s by a cheap signature; saved once a change has stood 4 s with no key held, and at
  the power switch off. On the unit, run from RAM twice: endless with two steps and sound 3 with an lfo were saved
  (`live: setup saved` 6 s after the last input; the store's snapshot on the NAND 2.3 s later), then restored 28 ms
  after the store mounted on the next start (`live: setup restored`; the lfo on screen). The test: `ui_live`
  (tests/live/run.sh, two simulator sessions on one store).
- A sample's change check (`sum_of`) now hashes words: a 12 s sample is a quarter of the steps, as a save may ask.
- **Not kept yet:** the master's effects and modulators, the mixer, the tape's settings; where a sound came from (the
  browser opens on its engine after a restart).

## E132: The whole setup kept; the store's main-loop passes from 39 ms to 6 ms (2026-12-04)

- **Kept across restarts now as well:** the master's effects and modulators (a modulator's target may be another
  unit's place: MODU gains the target's unit), the mixer (levels, pans, bank), the tape's settings (speed, levels,
  track, direction, count-in, loop; not its contents), and where each sound came from (the browser's preset).
  The tape and the mixer are too big to put again (the tape's 40 MB), so a new ABI 6 amendment, `JIM_FLAG_LIVE_LOAD`:
  the host gives such a module's `load` its live state from the audio path between `process` calls
  (`jim_os_load_live`, `CMD_LOAD`). Test: `ui_live` (a preset's name, the tape's speed, mixer level 1, a master eq).
- **Which part moved** is logged at debug (`live: changed: ...`): on the unit, idle for a minute, nothing; each
  change saved once. The tape's and mixer's restored settings land a pass after the restore, so the first check after
  it takes the baseline (no save at every start).
- **The 36 ms pass** (SOUND20's log) was the store's snapshot, not the setup. Timed on the unit, its first step:
  summing 81 KB 26.4 ms (about 130 cycles a byte from SDRAM), the header 3.5-6 ms; a later page step 13.7 ms (a
  block's summary, an erase and a page). Now: the sums 8 KB a pass, and the loading side sums page by page as it reads
  (same FNV-1a, so snapshots on units read as before); the writer's block work is a step of its own
  (`jim_yaffs_ready_step`: TE's checkpoint a block at a time, a block's summary, a new block's erase), taken a pass
  each before a page. On the unit, three saves: the longest pass in their windows 5.6-5.9 ms (was 36-39). A store
  step over 8 ms logs `store: slow step: <job> chunk <n>, us <t>`.
- **The emulator gate under load:** two agents building at once (load 19) left TE-BOOT's installer unfinished inside
  the gate's fixed 8 s; the gate now runs the same install again for 45 s when it hasn't finished (the check unchanged).

## E133: The owner's tape and inputs list: four lanes with waveforms, the click on the tape's beats, slot lists (2026-12-04)

Simulator only (the unit not run): the owner's list of 2026-12-04, built in one tree.
- **The click lines up with the tape** (the owner: "beat one is lining up to where I would expect beat two"). The tape's
  bars were 120 BPM from the tape's start while the clock counted ticks from boot, so the two never shared a phase.
  Now the tape is the song's timeline: an ABI 6 amendment gives a multitrack a cue (`jim_clock_cue`); it writes the
  head's frame when it starts rolling, a loop goes round, it jumps, a scrub or wind ends while playing, or the
  count-in ends, and the host moves the clock there before the next chunk (`jim_clock_locate`: multiplies only, to a
  256th of a frame; `test_clock` sweeps it against a 64-bit reference at 40-300 BPM). The tape's ruler, loop steps,
  bar jumps and chop follow the clock's tempo and meter.
- **The tape's screen:** four lanes (a track's key again: the other four), each take a waveform from peaks the
  recording keeps (a byte a 256 pool samples, a 513th of its memory); beats numbered in their bar; the tape's ends
  bright with nothing beyond; the last take's end dashed; bar.beat under the time; shift held lights the four lanes
  (ABI 6 amendment: `JIM_MKEY_SHIFT`, shift down and up for a module that asks); shift + orange zooms (1-32 s),
  replacing the out level. Punch-in (rec held while playing), the loop's end ending a recording unless shift +
  green's click, erase on shift + stop.
- **One pop-up** (`jim_ui_big`, the octave's): the shell's `flash` and a module's draw use it (the tape's zoom and
  bank).
- **Slot lists:** shift + tape (multitracks), shift + mic (inputs: mic, line in, library; the chosen one the input
  for everything; its name in the bottom bar while heard and on a sampler's page), shift + COM (recorders: the
  album's, now in the catalogue). The samplers' "no sample" and sampling pages say shift + mic changes the input.
- **The metronome's volume:** a labelled bar ("49%" alone read as swing).
- **L1:** bank B overflowed by 440 bytes (the tape's two banks of key help and new strings): the tape's rodata moved
  to SDRAM with the other modules' (op1.ld; its audio path reads none). Bank A2 by 28: the pop-up's words in SDRAM
  and the shell's new fields packed; 16 bytes free there now.
- **Cost (simulator cycles, instruction-level, no cache model):** ~~playing 1008 to 817 cycles a frame, recording 1317
  to 1140~~ **wrong** (found in E134): bench_tape fills tracks 5-8 with shift + T1-T4, which the bank latch of that day
  ignored, so it measured four takes, not eight. With eight (E134): playing 1009, recording 1341 (was 1006, 1317).

## E134: JimOS owns the storage: one filesystem, real files, a plain driver (2026-12-04, platform lane; ADR 0011)

The storage rebuilt as ADR 0011 decided: blocks 132-4095 one YAFFS2 filesystem, every file in it JimOS's; TE-BOOT the
one constraint (SAFETY.md S3). Not yet on a unit.

**What it is** (`platform/op1/src`):
- `yaffs_fs.c`: an object table (4,096: id, type, parent, size, newest header, pages on the chip, name) and per file a
  chunk map, 3 bytes (block << 6 | page) a 2 KB chunk, in one pool; a hash by id, one by parent and name; per block its
  sequence, pages written and pages live. 1.5 MB in all.
- **Mount**, a bounded step a main-loop pass: every block's first 8 spare bytes; then the used blocks newest first (as
  YAFFS2 scans), each its summary (page 63, 768 bytes) or else its pages' tags (tags ECC corrected); the first header
  seen for an object is its newest, so a live file's map is sized once from its tags, a removed file's data only
  counted; then the live objects' names (256 bytes a header); then the namespace (leftover temporary files and older
  duplicates of a cut rename queued for removal).
- **Writes** through a queue (3 MB): the call copies and returns; a page a pass: the file's header under a temporary
  name (size 0), its chunks, its header under its name with its size (the rename), then the file it replaced removed
  as TE removes. Reads see the queue. Streams (the album) go the same way, their first chunk held and written last.
  Every block JimOS writes gets a summary; each is erased by JimOS before it is used.
- **Garbage collection** in the background, the used block with the fewest live pages first (any block), its tags read
  and checked page by page against the index before the erase; blocks without a summary rewritten when there is room.
  A failed program retires its block (live pages moved out, then marked bad as the datasheet says, p. 107); a failed
  erase marks it at once. /OP1_vdk.ldr and /samsung.dat are never written or removed, and a block holding a live page
  of them is never collected.
- `nand_write.c`: blocks 132-4095 only, never a marked block, a page only well-formed (its own second implementation
  of the ECCs) and only erased (known for the block it erased itself, its pages in order; read first otherwise).
- `store_nand.c`: jim/hal.h's frozen interface; `store_usb.c`: list, read, write (streamed, CRC-checked), remove over
  requests 9-12, and `jimos ls / pull / push / rm / backup / restore`.
- Gone: region A, the RAM snapshot store and its fast-mount fingerprint, the page mark and ownership guards, the
  special big-file path, the BCH code, three experiment images: 5,861 lines of C out, 4,522 in (tests included).

**Proofs** (SAFETY.md S3):
1. `test_yaffs` over a NAND in memory that counts any breach of the chip's or S3's rules (`support/nand_ram.c`): a mount
   of a filesystem laid out as TE's code leaves one (newest copy, a removal, a checkpoint, a bad block, a summary with
   a gap, a header without extra information); writes, rewrites, removal, read-your-writes; a power cut at every flash
   operation of a rewrite and a new file (16 points): old or new, never part, no temporary file after the cleanup;
   garbage collection over 24 MB written to a 9 MB NAND (the reserve never touched); the reserve refusing writes;
   a failing program and erase (both blocks marked bad, nothing lost); refusals; streams. 0 breaches. `test_store`:
   the core's store, the samples and the USB requests over it.
2. op1emu, `scripts/emu-nand-write.sh`: the driver's refusals (blocks 0, 3, 4, 79, 131; marked blocks; seven malformed
   pages), 64 pages written and read back, a block marked bad: all green; only blocks 4002-4004 changed; TE-BOOT's
   installer after it returned 1, blocks 0-3 unchanged.
3. op1emu, `scripts/emu-yaffs-write.sh` (SOUND20 the package): over a drive TE-BOOT's installer had written, JimOS's
   code wrote, rewrote, streamed 3 MB, removed and collected (31 blocks used, TE-BOOT's checkpoint dropped, blocks 0-131
   untouched); TE-BOOT's menu then came up as over the base, its start changed only its checkpoint (block 140), every
   file read the same after; its installer installed over it (blocks 0-3 unchanged) and JimOS's files stayed; JimOS
   mounted and wrote after it; 18 power cuts through a rewrite: the preset old or new each time, TE-BOOT's menu over
   each, its installer over one. `scripts/emu-store-yaffs.sh`: jimos-os installed by TE-BOOT, a 300 KB sample pushed
   over USB/IP (1.6 s, on the NAND when the tool returned) and pulled back the same, a reboot, a reinstall over
   JimOS's drive, a mount after it. `scripts/emu-album.sh`: a 6-minute side (63.5 MB) streamed and read back.
4. The emulator gate now installs over a drive JimOS's code wrote; jimos-os passes it.

**Mount cost** (a generated unit-shaped drive, E119's numbers: 3,139 used blocks with summaries, 1,570 gaps, 268 bad,
4 checkpoint; 331 files, 169,950 chunks): 12,472 reads, 2.61 MB, in 1,191 steps of at most 2,756 bytes' worth
(~3.9 ms); the chunk pool 497 KB of 1.19 MB. At the core's read rate (E120: 1.42 us a byte, ~30 us a command) about
**4.3 s** on the unit, as E127's full mount (4.7-5.1 s); there is no fast mount any more. The bytes are the summaries
(3,139 x 768): the lever is the read rate (the controller's page mode, which wants DMA, whose channel is the audio's;
or a leaner core loop), not a special case.

**Not yet seen on a unit**: the mount's time, the main-loop passes while writing (a program is ~2,112 bytes out by the
core, then tPROG), the queue's rate (about 250 pages/s expected), a sample's synchronous load (2 MB about 3 s at
the core's rate), and what writing does to the unit's 268 retired blocks' neighbours. Writes still queued when the
power goes are lost (as the RAM store's unsaved changes were).

## E135: The new storage driver on the unit, first runs (2026-12-04, platform lane)

Run from RAM (the owner's go-ahead), over the drive as SOUND20 and the old store left it.
- **First run:** the mount failed after 68 objects. One header claims a file over 128 MB, and the driver failed the
  whole mount on it. Now such a header is kept as unreadable (counted as "odd headers": 1 on this drive).
- **Second run:** mounted in **5.2 s**, 13,327 reads, 2.8 MB (about 1.8 us a byte by PIO); 3,260 used blocks, 436
  free, 268 bad; 401 objects, 88,278 live chunks (176 MB); 3 bits corrected, none uncorrectable. Two steps far over
  budget: counting live pages did a whole file's map in a step (202 ms), and compacted every map at the end (314 ms,
  a third of a second of main loop).
- **Third run**, those fixed (1,024 map entries a step, resuming inside a file; no compaction at the end): mounted
  in **2.9 s**, 7,605 reads, 1.3 MB. Between the runs the background collection had reclaimed about 1,750 blocks of
  dead data (the old store's copies): used 1,506, free 2,190. The longest step 46 ms (a big file's map allocated
  and zeroed during the scan), the rest under 10 ms.
- The old setup didn't come back: it lived inside the old store's snapshot, which this driver doesn't read (no
  readers for old formats, ADR 0011).
- Next: page reads by the controller's DMA (DMA2: its pins are Port H, the MAC's, HRM Table 9-4 and p. 6-110) with its
  hardware ECC (E136).

## E137: Tape speed moves the tempo; shift + T for 5-8 again; the mixer one track at a time (2026-12-04; first logged as a second E134)

Simulator only (the unit not run yet). The owner's list:
- **The tempo follows the tape's speed.** The cue (`jim_clock_cue`, ABI 6 amendment) gains `speed_q16`, written by the
  tape every block (memos included); the host's main loop runs the clock at the clock module's tempo times it
  (`follow_clock`, audio.c), kept to 40-300 BPM. The tape's grid is in tape samples (the clock's tick times the speed),
  so its bars stay on the recorded audio; its cue to the clock is the head over the speed (the clock's time). The
  tempo page shows the tempo heard, and the one set beside it while they differ. Tests: `tape_tempo.jss` (+12 st:
  240 BPM, -12: 60), `test_cue` at +12 (the cue half the head's samples, a bar on the tape still 88200).
- **Tracks:** shift + T1-T4 tracks 5-8 again; the latch (a track's key again: the other four) taken out. Lane numbers
  white, the selected orange; shift held lights all eight (shift + lift takes all eight).
- **Bouncing, the meter shows what is recorded:** the live input plus the other tracks, at the record level
  (`test_bounce_meter`). The meter now looks at every 4th frame (as the mixer's).
- **The mixer, one track at a time:** the number keys 1-8 and the arrows choose a track (T1-T4 were tried and taken
  out the same day: they are the mixer key's pages, mixer, EQ, effects, modulators); blue its level,
  green its pan, white and orange kept for sends. A strip a track: a meter in the track's tape colour after its level,
  the level a tick across it, its number beside it while turned, the pan a mark. test_mixer's golden hash unchanged (the same moves, made by choosing tracks: the mix is bit for bit the
  same). The UI kit: `jim_ui_track_colour`, `jim_ui_meter_db` (shared by the tape and the mixer).
- **bench_tape was wrong since E133** (above): a latch ignored its shift + T. Now (simulator cycles, 8 takes): playing
  1009 a frame, recording 1341, process_tracks 1207; before E133 1006, 1317, 1172. The 2% while recording is the
  peaks; process_tracks' 3% the bounce-aware meter. Mixer unchanged: 85 / 135 / 171.

## E136: NAND page reads by the controller's page mode (DMA2) and its ECC (2026-12-04, storage lane)

Proved in op1emu; **not yet on a unit** (the lead's run below). The core's reads (nand_read.c: a register handshake a
byte, 1.4-1.8 us each on the unit, E120, E134) made the mount 2.9-5.2 s and loaded samples at ~0.6 MB/s.

**The manual** (ADSP-BF52x HRM rev 1.2): ch. 20, "Page Read" (p. 20-8) and its procedure (p. 20-14); NFC_CTL's page
size, NFC_RST, NFC_PGCTL, NFC_ECC0-3, NFC_COUNT (p. 20-17 to 20-23); the DMA map, Table 6-7 and the note on p. 6-111
(the NFC shares DMA0 with the PPI on port F, DMA2 with the MAC's transmit on port H; the pins decide); Table 9-4
(port H, PORTH_MUX 00: NFC); DMAx_IRQ_STATUS (Figure 6-7); Table 5-3 (DMA2's interrupt, SIC bit 30).

**The channel: DMA2.** The OP-1's panel is on port F's PPI (DMA0) and the NAND on port H (TE-BOOT's PORTH_MUX 0x00CC,
the stock application's 0x000C: bits 1-0 00, NFC D0-7; E23, E28), so the NFC is peripheral 2 on DMA2, its default
map. The driver checks before the first use (reads only): DMA2_PERIPHERAL_MAP PMAP 2, a peripheral channel, not
enabled; no other channel 1, 3-11 mapping peripheral 2; SIC_IMASK0 bit 30 clear. Otherwise the page mode stays off
(the core's path). DMA0, DMA3 and DMA4 are never written. The stock application reads its NAND by DMA as well, 512
bytes at a time (static reading: its code writes NFC_PGCTL and reads NFC_ECC0-3, and remaps the channels: DMA3's map
0x2000, the NFC; the audio on DMA1 and 2).

**The driver** (`platform/op1/src/nand_write.c`, `jim_nand_read_parts`, ~150 lines; in the write driver because
NFC_PGCTL is refused in the read-only file, SAFETY.md S3; no rule changed): nand_read.c's read commands (00h, address,
30h, R/B, `jim_nand_read_begin`), then per 256 bytes, NFC_CTL's page size as TE-BOOT leaves it (0x0021 on the unit,
E112; NFC_CTL is written only if it said 512, and then only that bit): NFC_RST's ECC reset, DMA2 set for 128 16-bit
words into memory, NFC_PGCTL's read start, DMA_DONE polled, PG_RD_STAT clear, NFC_ECC0/1 read; then the spare by
the core when the parts reach the page's end, in the same read. The data cache is off (DMEM_CONTROL 0x1001), so no
flush; a buffer outside SDRAM and L1 data banks A/B (the scratchpad: the stack) is refused before any command. A
failed or timed-out read drains a page read the controller still holds, turns the page mode off for the session, and
the caller reads by the core (logged once: `store: nand: a read by the core, page mode state N, dma2 map M`).
- `yaffs_fs.c`: a flash callback `read_parts` (optional: the host tool and the simulator compute the ECC as before):
  summaries (768 bytes), headers, file chunks and garbage collection's copies read in whole 256-byte parts in one
  command, checked with the NFC's ECC against the spare's words (`jim_yaffs_correct_part_ecc`); a chunk read to its
  end brings its spare in the same read (one command instead of nine). A byte read by the page mode counts an eighth
  in a mount step's budget (`DMA_COST_SHIFT`, to be tuned by the unit's numbers).
- `test_yaffs`: the mount and reads with and without `read_parts`, the same; a bit flipped in a chunk and in a
  summary corrected either way; two bits in a part refused, the other parts of the chunk still read.

**In op1emu** (it models the NFC's DMA page read and ECC, `src/cpu/nand.cpp`; it moves the data when the channel is
enabled and leaves PG_RD_STAT set, so the driver also accepts NFC_COUNT 256 after 2 us):
- `scripts/emu-nand-dma.sh` (new): TE-BOOT installs `jimos-os-nanddma`, which reads 256 pages of the storage area
  both ways (the blocks in use): **0 pages differing in data or spare, 0 whose ECC differs from the software Hamming
  (2,048 parts), the NFC's ECC equal to the words TE's installer stored on all 1,424 parts with ECC** (624 blank:
  mkyaffs2's pages), 0 failed, the page mode still on, a stack buffer refused. The mount read by the page mode, none
  by the core. Emulator times (instruction counts, no bus timing: indicative only): a whole page 91 us by the core,
  23 by the page mode; a summary 35 and 7.
- The emulator gate on jimos-os, `scripts/emu-nand-write.sh`, `scripts/emu-yaffs-write.sh`,
  `scripts/emu-store-yaffs.sh` (SOUND20 the base package): all pass (the 300 KB sample pushed and pulled back the
  same, the mount by the page mode).

**For the unit** (the lead; from RAM, read only): `./jimos run build/bfin-sim/platform/op1/jimos-os-nanddma.ldr`,
then `./jimos log --target device --for 60 | grep -E "nanddma|store"`. Expected: `page mode state 1, dma2 map 8192`;
`pages failed 0`; `pages differing: data 0, spare 0`; `pages whose ecc differs 0`; `stored ecc ... differing` small
(a weak bit the ECC corrects, E120: 2-5 a mount) against thousands the same; the whole page's time both ways and
kB/s (by the manual's timing, NFC_CTL 0x0021 at 80 MHz SCLK: about 0.2-0.3 ms a page against ~3 ms, ~7 MB/s). Then
jimos-os: `store: mounted at ms` against E134's 2.9-5.2 s, and `nand page mode: reads N, by the core 0`.

## E138: The owner's fixes: help wraps, loops on bars, the loop moved at its end, module settings (2026-12-04; first logged as a second E135)

Simulator only (the unit not run). The owner's list, and principle 6 (architecture.md: one state, read by all,
changed by asking) written into the architecture, the module plan and AGENTS.md, with the work it implies planned in
docs/plans/core-state.md (ABI 7).
- **Help wraps** a line's text at its column (a note across the page, a control's text to the shift column, the shift
  variant to the edge), the line taller by its extra rows; the tape's "hold + play or a key: rec" ran into its shift
  column before.
- **The tape's loops sit on bars:** loop in and out take the nearest bar line, green moves a point a bar a detent, a
  loop is a bar at least; the bar's number flashes green a second (`tape.snap`). The loop icon a little wider.
- **Shift + an arrow** moves the head a bar, looping or not; playing round a loop it moves the loop by its length
  when the pass ends, the next place shown faintly with dashed edges (`tape.next_loop`). **Stop twice**, looping:
  the loop's start. **Rec held** while playing round a loop records on round it (a punch overdubs every pass).
- **The sequencer key** from tape or mixer opens the sequencer of the instrument the keyboard plays, not the one seen
  last.
- **Module settings** (ABI 6 amendment): `settings` (names and choices), `setting()` (the choice now, main loop) and
  `JIM_EVENT_SETTING`. The module keeps the values in its state (its save and load keep them). The settings page lists
  each loaded module with settings after its own rows; on one, its settings in a column beside; an orange click
  enters it, white changes one, a blue click goes back. The tape's: stop inertia (off, 0.2, 0.4, 0.5, 0.75, 1.5 s)
  and the loop's end (stops rec, overdubs), saved in the byte the out level had (old saves: as at start).
- Tests: test_tape (snapping, shift + arrows and stop twice, a punch round the loop, the settings saved), the
  sessions settings (settings-tape.png), storage, tape_features, m5_pages. The tape's loop tests use a 480 BPM clock
  (a bar 0.5 s) to fit their four seconds of pool.
- **L1 bank A2** overflowed by 424 bytes (the settings column's line buffers): those and the shell's five help titles
  moved to SDRAM (main loop only, written before read); 248 bytes free there now (was 12). bench_tape unchanged
  (playing 1009 simulator cycles a frame, recording 1341).


## E139: The sample library over the whole drive (2026-12-04, library lane; ADR 0011)

Simulator and host tests only (the unit not run). The owner: "if it exists [on the drive] it exists in JimOS": no
import; the library lists every audio file where it is, by folder.

**The drive's `.raw` files** (two copies from the unit in `local/drive/`, not committed): headerless signed 16-bit
little-endian mono at 44.1 kHz, with high confidence. Little-endian: read that way, adjacent samples correlate 0.999
(acidrone) and 0.895 (drum_4); big-endian, 0.03 and 0.09 (noise). Mono, not interleaved stereo: the lag-2
correlation is below lag-1 (0.9958 against 0.9989; 0.742 against 0.895), as one channel's smooth signal gives, where
interleaved channels give the reverse; only 21 of 10,293 sample pairs are equal; drum_4 has an odd number of
samples (253,549). 44.1 kHz: acidrone's autocorrelation peaks at 669 samples, 65.9 Hz, C2 (65.4 Hz) 13 cents sharp at
44.1 kHz; drum_4 is 5.75 s, a drum kit's length.

**The library** (`core/os/src/store.c`, `jim/store.h`; the module ABI's `jim_samples`, an ABI 6 amendment in
`jim/module.h`):
- A sample is its path (`content/audio/factory_synth/acidrone.raw`); sounds keep that path in MODL's sample field
  (up to 96 characters; the field's layout unchanged, format 1; tests/test_sound_format.c's frozen bytes updated).
- Audio: `.wav` (16-bit PCM 44.1 kHz, mono or stereo mixed down), `.aif`/`.aiff` (AIFF, AIFF-C `NONE` or `sowt`, the
  same), `.raw`; any case; files under 64 bytes (placeholders) and other rates are left out. `jim_samples_read(path,
  frame, into, max)` reads a piece from any frame into 16-bit mono (byte-swapped or mixed down in 2 KB pieces).
- **The walk** (`jim_samples_step`, every pass from `jim_os_tick`): depth-first from the root, a directory's files
  then its directories, 8 deep; a step lists at most 24 entries, reads at most 2 WAV/AIFF headers and changes
  directory at most once (the driver's first listing of a directory scans its object table), then returns. It starts
  once the storage is ready, waits on -2, and is redone when `jim_storage_info.changes` moves (new in `jim/hal.h`:
  the filesystem's name changes, `fs.gen` on the unit; polled every 500 ms) or JimOS adds a sample. It builds into a
  second index, shown when whole (64 folders, 768 files; about 94 KB of SDRAM for both). The top: the folders that
  hold audio, `samples` first, then the drive's in name order.
- **The browser** (`modules/library`): folders as rows (an arrow: an orange click enters), a blue click goes back to
  the folder it came from; in a folder each sample with its size and length ("23 kB 0.3 s"); "reading the drive"
  until the first walk. Green click plays again (the blue click is "back" now, as everywhere).
- **Loading in pieces:** a sample is read 64 KB a pass (`JIM_LIBRARY_PIECE`, ~8 ms of NAND by DMA at E136's
  7.8 MB/s; a 1 MB sample whole would be ~130 ms, a stall). The library module loads into its own memory a piece an
  `idle()` ("loading" under the list). A sampler taking a sample (`jim_os_take_sample(path)`, a sound's sample at
  load): the new source is prepared and its first piece read at once, the rest a piece a pass
  (`audio.c`'s staged put), and only then does it replace the old one, which plays meanwhile; the bar says
  "loading NN%", then the sample's name. A newer put for the place drops the one loading.

**Tests:** `test_store` (on the unit's driver over a RAM NAND: the walk only once mounted, folders and entries,
formats and byte orders, pieces from any frame, rewalked on a change with the old rows shown meanwhile, kept across a
restart), `test_library` (folders, back, pieces with "not ready", the request by path), `test_sound_format` (a path,
96 characters). Sessions: `tests/ui/library.jss` (new: fixtures from `tools/gen_test_samples.py`, synthetic tones in
.raw and stereo .wav; golden/library-folders.png, library-folder.png, library-sampler.png: a 2 s tone read in 3
pieces into the synth's sampler), `library_preview.jss` (through the samples folder), sampler and drum sampler
sessions (a sample by path).

**For the unit** (the lead): run jimos-os, open the library (shift + mic, library), then
`./jimos log --target device --for 30 | grep -E "samples:|loop:|its sample"`. Expect `library: folders N, samples
M, steps S` within a few seconds of the mount (content/audio/* and user/audio/* as folders, samples first), and
`longest: ... tick` staying under ~20 ms while it walks (a directory's first listing is the driver's scan: if a step
runs long, that is where). Enter content/audio/factory_synth: acidrone at its pitch (C2), "42 kB 0.5 s"; take a long
drum kit into the drum sampler (orange click): `its sample read: bytes ... in pieces N` and no pass over ~20 ms.

## E140: A swapped module's state lands in slow memory (2026-12-04, platform lane; observed, not fixed)

**Seen on the unit** (main a8b213b and the library merge, RAM runs): at boot `module: source: sub (state fast)` and
`drumsynth (state fast)`; when the setup is restored 2 s later, `sub (state slow)` and `drumsynth (state slow)`. The
cpu line goes from synth/sub 1 to 4 per mille idle.

**Why** (core/os/src/audio.c, `put`): the new module's state is allocated before the old one is freed (the swap
never glitches: the old one is freed once the audio path has let go). The fast arena can't hold two copies of a
source's state, so the new one falls back to slow memory. The same holds for every sound load at a place whose state
is fast: every other load runs from SDRAM.

**Next:** a fix in `put` (or a second placement once the old state is freed), with the core-state work (ADR 0012),
which rewrites the same code. Measure a heavy patch's cost both ways on the unit first.

## E141: ABI 7, the core's state and its actions (2026-12-04, core-state lane; ADR 0012)

**Question.** The owner's principle 6 built (ADR 0012): one state every module reads, changed only by actions any
module posts, through a reducer before each 64-frame chunk. Does it behave on the unit, and what does it cost?

**Built** (`lane/core-state`, d457b0c): `jim_state` (transport, input) in `jim/module.h`, `config->state` and
`config->post`; `core/os/src/state.c` (the reducer) with `tests/test_state.c`; the clock follows the state's tempo
and rate (heard = tempo x rate; `grid_q16` the tempo's tick at rate 1); `LOCATE` in frames as recorded. The
metronome, the tape, the samplers, the shell's transport keys and the input moved over; `clock_out`, `cue`,
`input_gain`, `config.clock` and the velocity-2 rec event are gone; tracks, album and the master's EQ by flag.

**Simulator** (Blackfin simulator cycles, compiled code): `bench_os_audio` one channel heard 14.8 -> 16.6 cycles a
frame, two channels 27.3 -> 30.9 (main's build from 16:15 against the lane's: mostly the reducer's drain and the
publish each chunk; about 0.02% of the CPU). `bench_tape` unchanged: playing 1009.4, recording 1341.6.
`bench_time`: the clock's publish and advance 169 cycles a chunk.

**Memory.** L1 data bank A2 overflowed by 152 bytes with the two action queues (256 bytes) in it; they are read only
when an action was posted, so they went to SDRAM (`MAIN_LOOP_DATA`): 104 bytes of A2 free.

**On the unit** (RAM run at 23:06, boot 21; `jimos do` and screenshots): the tape at +9 st with the tempo page showing
201.8 BPM heard, "set 120.0 / tape speed"; the click on while playing, off at stop (the metronome no longer takes the
keys); the tempo turned to 121: the tape's speed went to 0 st and its bar numbers moved (a new grid), still playing.
cpu 142/157 permille, late 0, no crash (the crash record on the unit, "already shown", is from an earlier boot). The
owner's setup put back (120 BPM, the tape at +2 st). Recording was not tried on the unit (it would have written to
the owner's tape).

**Not done:** the library's take request as an action (core-state.md 7b); E140 (a swapped module's state in slow
memory) is untouched.

## E142: A sampler's input is the input's own; the library's sample by action (2026-12-05, sample-input lane)

**Question.** The owner (2026-12-05), trying the unit: on a sampler, the mic key should open where the sample comes
from. With the mic or the line in, "hold a key to sample"; with the library, the library's browser, any sample on the
drive loaded straight into the sampler. Input modules are self-contained and hand an audio file to an instrument that
wants one. Before: the sampler always opened its own "hold a key to sample", whatever the input; the library's
orange click reached the sampler through a hook in both platforms' main loops that knew the library by name and read
its memory (core-state.md 7b).

**Built.**
- `JIM_ACTION_TAKE_SAMPLE` (ADR 0012 amendment): the value is a sample's id, `jim_sample_entry.id`, the drive index's
  walk count (21 bits) above the file's place (10 bits). `jim_samples_path` refuses an id from an older walk (the
  index rebuilt: the place may be another file). The reducer leaves it for the main loop (`jim_audio_take`, a count
  and an id); the shell loads it into the instrument on screen (`jim_os_take_sample`). Gone: both platforms' library
  hook, `jim_library_take_request`, `jim_os_slot_state`.
- The shell: a sampler (`JIM_FLAG_INPUT`) on screen with an input module as the input: mic opens that module's page,
  heard (`SET_MONITOR` 1); the inputs list from the sampler lands on the module's page, or (the mic or line chosen
  from it) the sampler's sampling page. The input module's page follows `monitor` from whoever asks (a view following
  its store): the sampler's orange click posts `SET_MONITOR` 1 and the page comes. A sample taken from a synth or drum
  page turns monitoring off, so the page closes back to the instrument.
- The samplers: the sampling page closes when the input becomes a module (read from the state, `seen_source`).
- The library refreshes its loaded sample's id each `idle` (the rows are read again anyway): the drive is walked
  again whenever any file changes, a setup save included, so an id kept from the load would soon be refused.

**Memory, found on the way.** In the simulator, with the album recorder in (it takes all but `RESERVE_SLOW`): sampler
1035 KB, library 2067 KB, drum sampler 2067 KB, in a 6 MB reserve with the hole a synth sample swap leaves (the new
copy is read before the old one goes, E139): the slow arena's largest free block 2004 KB, so the drum sampler got no
memory at all ("no sample", and a take into it loaded nothing). The unit's arena is the same.
- `RESERVE_SLOW` 6 -> 8 MB (ADR 0009 amendment). The recorder's room in the simulator 1:22.8 -> 1:10.9 (goldens
  `album-recorded`, `m5-album`: that label and the overview's scale, looked at).
- `set_source` takes the big memory before the state (first fit: a block freed for the bulk was split by a state that
  fits anywhere).
- No room for a second copy: the old instrument goes first (put again without its sample), and the sample follows
  once its memory is back (`follow_input`, up to 100 passes, then "no memory for it"). Checked with the reserve put
  back to 6 MB: "the old sample freed first", the tone read in 3 pieces, the drum sampler 2.00 s, back on its page.
  At 8 MB the session's case doesn't need it.

**Tests.** `tests/ui/sampler_input.jss` (the owner's flow in both samplers; golden `sampler-input-library.png`);
`test_state` (`TAKE_SAMPLE`), `test_store` (ids; one from before a rewalk refused), `test_library` (the click posts
the id once). check.sh and check.sh --device pass. L1 data bank A2: 80 bytes free (the take relay; the waiting path
in SDRAM).

**Not done:** a run on the unit (the owner was using it). The device check: library as the input
(`jimos do "down shift; press mic; up shift; ..."`), a sampler and a drum sampler, a sample each from the library,
`jimos log` for "its sample read" and no "no memory".

## E143: SOUND22 crashed at every start: a sampler's saved state read misaligned (2026-12-05, platform lane)

**Seen:** after a RAM run the unit restarted over and over before USB came up; the installed SOUND22 did too. A
jimos-os-nostore image (new: never mounts the storage) installed from TE-BOOT stayed up; from it a RAM run of
SOUND22's image crashed 2.2 s in and left its record: misaligned data access, PC `load+0x58` (the sampler's), from
`prepare_load`, from `jim_audio_collect` (E139's piece-a-pass loading), `in` at 0x02002AD2.

**Why:** the setup restore put the synth's saved sampler sound back; with a sample, E139 stages it and keeps its saved
state in `staged.data`, a byte array at a 2-byte offset. The sampler's `load` reads it as its own struct of 32-bit
fields; the Blackfin faults on a misaligned 32-bit read (the simulator and the host don't).

**Fix:** the core hands `load()` 8-byte-aligned data always (ABI 7 amendment, module.h): the buffers it keeps are
`_Alignas(8)`, and a saved state elsewhere (a chunk in a sound file) is copied to an aligned buffer first.
`test_graph`'s `test_load_aligned` gives a module its state at each of 8 offsets (fails without the fix). On the unit
(RAM run, same drive): the setup restored, the sampler's 144,896-byte sample read in 3 pieces, no crash, 0 late.

## E144: Module memory by role (2026-12-05, platform lane; ADR 0013)

**Built:** `core/os/src/memory.c`: the platform hands the core regions (fast: L1 A2 4 KB, B 5 KB, A 6 KB; big:
`.slow` 16.4 MB and the 31 MB below the code); the core carves a share per role (multitrack 5568 + 31 MB, synth
source 1376, drum source 1120, mixer 768, album 6 MB) and shares the rest. A source put while its share is held starts
elsewhere and is moved into it once the old one is let go (`CMD_MOVE`: the audio path copies it between chunks; the
main loop skips its idle and background meanwhile); a state with a pointer into itself stays. A role's big share held:
the old module goes first, the new follows. The tape and the drum are put like any module (no platform memory by name);
sub's and the tape's code and sub's, the EQ's and drive's constants go to SDRAM (L1 code 39.5 -> 17.3 KB). The shell's
take_room/take_waiting and RESERVE_SLOW are gone. `tools/check_l1.py` in `check.sh`: every bank's room, failing under
256 bytes. Main-loop-only arrays out of A2 (catalogue, effects list, pending frees): A2 72 -> 424 bytes free.

**Also fixed:** `collect()` never freed states in the second fast arena (the "synth's" 2 KB): each swapped-out source
there leaked until restart (E140's cause on the unit, beside the two-copies problem).

**Tests:** `test_graph`: `test_roles_fast` (a swap starts slow, is moved, sounds the same; 40 swaps end in the share;
a self-pointing state stays), `test_roles_big` (the album's share held: the old first, the new follows). All 39
sessions pass (`sampler_input.jss`, E142's flow, included); album-recorded.png and m5-album.png: the room label 1:10.9
-> 0:35.6 (the 6 MB ring), looked at.

**Unit (RAM runs, the owner's setup: a sampler on the synth):** at boot every role's state is fast; the restore's
drumsynth and sampler start slow and are moved within 0.2 s (`memory: moved to its fast share`). A/B against main on
the same boot, the 10 s cpu line at rest: synth/sampler 2 -> 1 per mille (fast), tape 105 -> 107 (its code from
SDRAM), all 121 -> 123; 0 late. Both builds show a 151 ms main-loop pass at the restore: the sampler sound's, not this
change (to look at).

**Clears measured (E144, unit, RAM run):** the core logs a clear over 4 ms. At boot the multitrack's 31 MB share takes
1.12 s and the album's 6 MB 0.34 s (memory DMA in 8 KB pieces, behind the video: about 28 MB/s); a sampler's 1 MB at
the restore 42 ms, part of the restore's 152 ms pass (the rest is elsewhere in the restore, to find). Next: clear freed
big memory a slice a pass in the background, so a new module's comes clean.

## E145: The worst case on the unit; a flat EQ cost 15 % (2026-12-05, platform lane)

**Why:** every module's code runs from SDRAM through the 16 KB instruction cache (E144). Measured with one module
busy; the worst case (everything at once) not. `jimos-os-load` (`platform/op1/CMakeLists.txt`): jimos-os-nostore with
the heaviest setup put at start, a module a pass (drive, EQ, delay and reverb on the synth; drive and delay on the drum;
EQ, drive and reverb on the master; two LFOs on the synth; the drum's arpeggiator holding at its shortest step and
longest notes), notes from `jimos do`. Never installed; the setup is never saved (no storage).

**First run, at rest (no notes; part of the setup refused, put in one pass):** all 481 per mille mean, 681 worst, 0
late. Per module: synth/eq 152, synth/reverb 103, the tape 109, drive 26, delay 25. Against the simulator's benchmark
(`bench_effect`, one 32-frame block): drive 25 (the same), reverb 48 (its delay lines in SDRAM on the unit: twice),
**the EQ flat 4, all six bands moved 130**.

**Found:** the core keeps values as the screen shows them (0..100) and sends `value * Q15_MAX / 100`: the EQ's flat
16384 comes back as 16383, 0.003 dB off, so every band counted as moved and ran its filter. Every EQ put from the menu
cost about 15 % doing nothing audible. Fixed in the EQ: a band within half a screen step (164, 0.12 dB) of flat is flat
(`test_eq`'s `test_flat_through_the_screen`, failing before).

**Open:** the run with notes and the A/B against module code in L1 (the unit went off USB mid-session).

## E146: Freed memory cleared in the background; long passes logged by stage (2026-12-05, platform lane)

**Why:** a module's memory is cleared when it is taken (the contract: state and bulk zeroed), by memory DMA at about
28 MB/s behind the video (E144): a sampler's 1 MB held the main loop 42 ms at a restore, part of a 152 ms pass.

**Built:** each free block in an arena knows how many bytes from its start are zero (`arena.c`: `clean`; a freed block
is dirty, a split or merge keeps what is known). `jim_mem_sweep` clears up to 32 KB of dirty free memory a main-loop
pass (about 1.2 ms on the unit), and a block taken is cleared only past its clean start: a sampler's 1 MB put a second
or more after the last one was let go comes clean at once. Memory as the platform gave it is dirty (SDRAM isn't zeroed
at start), so the boot's shares are still cleared when taken (the multitrack's 31 MB, 1.12 s). `test_graph`'s
`test_sweep`.

**The long-pass log:** `jim_os_pass_begin/mark/end` (`core/os/src/pass.c`): a main-loop pass over 20 ms is logged with
each stage over 1 ms (`loop: long pass: us N, keys .., os .., collect .., sweep .., load .., album .., library ..,
shell .., idle .., draw .., store ..`). The unit's next run says what the restore's other 110 ms and a sample take's
95 ms are.

## E147: A restored setup saved again with nothing touched (2026-12-05, platform lane)

**Seen (E144's runs):** `live: setup saved` about 8.5 s after every start, no key touched: a NAND write each start.

**Cause:** the setup's baseline (what was restored, as it reads) was taken 500 ms after the restore. A restored
sampler's or drum sampler's sample loads a piece a pass (E139) and on the unit is still loading then; once whole, the
setup read differently from the baseline, and was saved once it had settled (4 s). Reproduced in the simulator with a
2 MB drum sample (33 pieces, 1 s): saved at 6.6 s.

**Fixed:** `jim_audio_settling()` (a sample still loading, a put waiting for its role's big share): the baseline waits
for it, then 500 ms. The restore no longer logs every part as changed. `tests/ui/restore_quiet.jss` (a new
`expect no log` in the simulator; `data/long.raw`, 2 MB of silence, and `data/drumsampler.setup`): fails before.

## E148: The worst case measured; a RAM run's false "switch off" at start (2026-12-05, platform lane)

**A RAM run sent itself to standby:** `jimos-os-load` runs vanished from USB twice. Its log (kept across the restart):
`os: power switch off: standby` in the first pass, `keys: read failed: 0x22` beside it, then `power switch on:
restarting` at 0.3 s, into the installed image. The switch's first reading was taken at once; every later change needs
three agreeing reads (E73). Now the first does too (`keys.c`): the switch is unknown, and nothing is done, for its first
300 ms. With it, the runs below stayed up.

**The worst case (E145's `jimos-os-load`, RAM runs, notes by `jimos do`):** eight sub voices held, the drum's
arpeggiator latched on six keys at its shortest step and longest notes, the tape playing, drive, EQ, delay and reverb on
the synth, drive and delay on the drum, EQ, drive and reverb on the master, two LFOs. 10 s windows, per mille:

| | A: every module's code from SDRAM (as released) | B: sub's, drumsynth's and reverb's in L1 |
|---|---|---|
| sub | 144 | 136 |
| drumsynth | 107 | 96 |
| reverb, synth / master | 103 / 100 | 99 / 99 |
| tape (from SDRAM in both) | 113 | 107 |
| EQ, synth / master (E145's fix) | 7 / 5 | 6 / 5 |
| all, mean / worst | 747 / 785 | 714 / 743 |

0 late blocks in both. The instruction cache costs about 3.5 points at the worst case (5 % of the audio's time),
spread over every module (the tape gained in B with its code unmoved: less contention). Only those three fit L1 with
the core (72 KB of module code against 31 KB free). Decision: module code stays in SDRAM (ADR 0013, item 7); the worst
case leaves 21 % free. Long passes there: `draw` 17-26 ms with eight keys held (the keyboard's screen), to look at.

## E149: A file read cost 41 ms of copying for 9 ms of NAND (2026-12-05, platform lane)

**Seen (E146's long-pass log, the unit, RAM run):** the library on a 530 KB factory sample: `idle 51 ms` a frame while
it loads, passes of 72 ms (14 frames a second). A probe around `jim_hal_store_read` (not kept): each 64 KB read 50.6 ms,
of which the NAND (its page mode, DMA) 9.1 ms, as E136 measured. The other 41.5 ms: `jim_fs_read` copying each byte from
its page cache, the bound reread from SDRAM every byte (a byte pointer: the compiler can't hoist it). With the data
cache off, every SDRAM read stalls the core.

**Fixed:** the valid part copied by `copy()`, which now goes by words (16 bytes a turn) whenever both sides share an
alignment, the head by bytes first; the rest zero-filled. Also `jim_samples_read` converts AIFF and stereo in place
(the raw bytes read straight into the output, narrowed forward) instead of through a 2 KB buffer: a piece is one to six
reads, not 32 (measured: no change in time, the call count wasn't the cost, kept for fewer page reloads).

**Result (the unit, same steps):** `idle` 51 -> 15 ms a 64 KB piece, passes 72 -> 37 ms. Every file read gains: the
library, sampler and drum sampler loads, the setup, sounds. Left: `draw` 19-22 ms a frame on the library's and the
keyboard's screens (the waveform and playhead), and the mount's 48 ms step (phase 3).

## E150: The unit with a sampler, a drum sampler and a take, measured after E146-E149 (2026-12-05, platform lane)

RAM runs of main on the owner's unit, the long-pass log (E146). The owner's setup backed up (`jimos pull live/setup`)
and put back after (`jimos push`, a restart, compared byte for byte).

| | before | now |
|---|---|---|
| a restore with a sampler (530 KB): the longest pass | 152 ms (E144) | 61 ms: the restore 19, the sample's last piece and put 27, a frame's draw 20 |
| a sample taken into the sampler: the longest pass | about 95 ms | 57 ms (the last piece and put 28, draw 22); no clear (swept ahead) |
| a library piece (64 KB) | 51 ms (E149) | 15 ms |
| the drum sampler, a 736 KB kit taken from the library | not checked on the unit | 12 pieces, moved to its fast share, the keys play slices (peak 0x702C, 0 late, 12 per mille); the put's pass 40 ms |
| the setup saved | | one pass of 30-40 ms (`live`) |
| the mount's block sort (1510 blocks) | one 22 ms step | resumed a step at a time (`yaffs_fs.c`); the mount reads the same (objects 320, chunks 88389), 409 steps |

**Left, by size:** every frame of a screen that moves (the library's and the sampler's waveforms, the keyboard's
screen with keys held) draws for 19-22 ms, against a 33 ms frame: the largest cost in the main loop now. A source's
put after its sample is read (27-40 ms), the setup's save (30-40 ms) and one 48 ms mount step (the scan's first, at
0.25 s, behind the boot screen). Boot clears the multitrack's 31 MB in 1.12 s (0.47 s in a RAM run: to understand).

## E151: The 20 ms frames were failed key reads, retried on every strip (2026-12-05, platform lane)

**Seen (E148, E150, the unit):** in some RAM runs every pass showed `keys ~2035 us`, and every frame of a moving screen
`draw` 19-22 ms. In others the same screens drew in 4-7 ms (`draw` the window's longest present 4.6-6.4 ms: the
library previewing, the sampler's page with its waveform, eight keys held on the synth).

**Cause:** 2035 us is the I2C driver's phase timeout (`twi.c`, PHASE_TIMEOUT 2 ms): the encoder expander (0x22) wasn't
answering (`keys: read failed: 0x22` at those runs' starts; the log says the first 8 only). The shell samples the
encoders between the strips of a frame (E91), and `jim_keys_sample` didn't count a failed read as a read: each of the
8 strips tried again, 2 ms each. The encoders were dead meanwhile.

**Fixed (`keys.c`):** a failed read waits the interval like any read; after 3 in a row, reads come 100 ms apart (a
dead chip costs 2 % of the main loop, not 16 ms a frame); and every 10 s the count of failed reads is logged
(`keys: reads failed in 10 s: N`). Why the chip stops answering (after a RAM run's start; a power cycle clears it)
isn't known: a bus recovery would be new writes to the I2C controller (SAFETY.md S4: evidence first).

**Also:** `bench/bench_os_draw.c`, the shell's frame drawn in 20-row strips as the unit does, in the simulator: the
synth page about 427,000 cycles a frame (1.1 ms at 400 MHz; flat memory: the unit's 4-6 ms is the instruction cache
and SDRAM). With `--profile-pc` it gives the functions.

## E152: Memory DMA's clears 4x faster: their zero was read from SDRAM (2026-12-05, platform lane)

**Seen:** a 31 MB clear (the multitrack's share, at every start) took 1.12 s, about 28 MB/s, in every start but one
RAM run (0.47 s, the panel's video probably stopped by a standby before it). Logged now at each start, read only
(`sdram: timing`): SDGCTL C41111C9, SDRRC 026B, AMGCTL 01F2 (E103's CDPRIO), DMA_TC_PER 0000, PLL_CTL 2000, PLL_DIV
0005: the same from NAND and from RAM.

**Cause:** `jim_op1_mdma_zero`'s source, one zero word read again and again, was a `static const`: in `.rodata`,
which op1.ld sends to SDRAM for bulk.c (E99's list). Every word written to SDRAM was a word read from SDRAM, the bus
turning round between them, behind the video.

**Fixed:** the word in `.bss` (L1 bank A, zeroed at start; 4 bytes). **Measured (the unit, RAM run, the panel
streaming):** 31 MB 1.12 s -> 0.278 s (114 MB/s), the album's 6 MB 0.336 -> 0.091 s. The start's clears 1.45 -> 0.37 s;
every clear (a module's bulk, E146's sweep) gains the same.

## E153: TE-BOOT's I2C bus clear, at every JimOS start and when the keys stop answering (2026-12-05, platform lane)

**The owner's approval (2026-12-05):** "do the encoder i2c research, I approve" (E151's question: why the encoder
expander stops answering, and its recovery, which writes to the I2C controller).

**Evidence:** op1emu's trace of TE-BOOT v2.30 at every start (`local/emu-runs/gate-20261205-232356/boot-default/
mmr.trace`, the first writes to 0xFFC014xx): TWI_CONTROL 0, TWI_MASTER_STAT 0x3E, TWI_INT_STAT 0xFF, TWI_FIFO_CTL 3,
TWI_CONTROL 0x80; then TWI_MASTER_CTL 0x8000 (SCLOVR: SCL driven low, HRM p23-31) and 0 in turn, 33 times 0x8000;
then 0x4000 (SDAOVR: SCL released, SDA low), 0, 0 (SDA released with SCL high: a stop); then its usual set-up (CONTROL
0x88, CLKDIV 0x4243). The standard I2C bus clear: a device a reset left in the middle of a byte (the expanders have
their own supply; the processor's reset doesn't reach them) holds SDA low, and every transfer times out (E151's
2035 us) until clocks let it finish. No device is addressed; nothing is written to one.

**Why only some runs:** every restart and power-on passes through TE-BOOT, which clears the bus; a RAM run (E45)
hands over without it, so a device stuck by the earlier run stayed stuck until a power cycle (E148's false standby,
E151's 20 ms frames, dead encoders).

**Built (`twi.c`, the one file that may touch the controller):** `jim_op1_twi_bus_clear`, TE-BOOT's sequence with
the same registers, values and order, its pulses at 100 kHz (5 us half periods; slower than TE-BOOT's, standard
mode for every device on the bus). Called at every JimOS start before the first transfer (`os_main.c`), and by the
keys after 3 failed reads in a row (then every 50 more, 5 s), logged with the controller's state:
`keys: bus cleared: reads failing, master stat XXXX timeout|nack`. `TWI_MASTER_STAT` as the last failed transfer
left it (BUSBUSY, SCLSEN, SDASEN, ANAK, DNAK, read before it is cleared) is also in the 10 s failure count, so the
next time says what the bus looked like.

**The unit (RAM run):** the start's clear, then every device answering: the key expanders (`keys: ready` as before),
the gauge, the codec; no failed read. The recovery path itself waits for a stuck device to be seen.

**Released (2026-12-06):** `SOUND24.OP1` (package sha256 c1f6fd3b…, main at 6d9ae9c): E143-E153 and the groove (ADR
0014). Before it: `check.sh --device --full` (77 Blackfin tests), 41 sessions, the four nets from RAM (hang, NMI,
crash, stall: each reported at the next start), the bursttest (20 s, `ppi 00080800` every second, 138 passes a
second, 0 late), a dry run from RAM, the emulator gate. Installed by TE-BOOT; its first start: the 31 MB clear 0.278
s (E152), mounted at 2.1 s, the setup restored and not saved again (E147), 0 late, 13.5 % at rest.

## E154: Gears: a subtractive voice with a backlash distortion, in place of Sub (2026-12-06, gears lane)

**Question.** Can a subtractive voice carry a distortion of its own, backlash (the slack between gears' teeth), and
replace Sub at about Sub's cost? (The owner, 2026-12-06: "classic subtractive synth with a unique distortion";
docs/plans/engine-series.md.)

**The voice.** `modules/gears`: Sub's voice (polyBLEP saws, the trapezoidal SVF and its ADSR, the shared voice bank)
with a shape that morphs sine, saw, square, narrow pulse; a second oscillator faded in with the detune; a square sub
an octave down; the level applied before the grind; grind before or after the filter. Grind is a drive (1 to 4) into
the soft clip, then backlash: the output follows the input only once it is more than the gap away (gap v²/2 of full
scale), then a gain of 1 / (1 - gap) / drive, then a one-pole high-pass at about 27 Hz.

**What we saw** (`jimos-render held1 ... gears 0=0 1=32767 5=0 6=0 2=0 3=G`, harmonics of E2 by a single-bin DFT):
- On a sine it adds odd harmonics only, rising with the grind: the 3rd at -20 dB (G 16000) and -12.6 dB (G 32767),
  the 5th at -29.8 and -23.6 dB; the even ones stay below -80 dB (the slack is the same both ways).
- Backlash leaves an offset. Held in the slack the output stays put; on a saw it trails a gap below the long rise and
  a gap above the drop, so its mean sits about a gap low: DC at -18 to -27 dB on the chords. A spring pulling the gear
  back fixed the sine but not the saw; the high-pass fixes both (DC -43 to -57 dB) and keeps the backlash pure. A
  voice stops only once the high-pass has settled, so a held offset can't click off.
- Level: the clean chords at -24.0 dB RMS, ground hard -21.9: the 1 / drive keeps grind from getting much louder.

**Cost** (`bench_engine`, Blackfin simulator, cycles per sample per voice, sustain, 8 voices; compiled code, which
E11 found within 1 % of the unit):

| | cycles | CPU, 8 voices |
|---|---|---|
| Sub, held8 | 155.4 | 13.6 % |
| Gears, held8 (saw, detuned: the default) | 171.7 | 15.1 % |
| Gears, high8 | 177.6 | 15.6 % |
| Gears, everything on (narrow pulse, detune, sub, grind at its top) | 328.5 | 28.9 % |
| the same, high notes | 346.1 | 30.5 % |

The first build cost 228.6 at its default: a saw sat just past the saw-to-square span's start and computed two saws to
make one. A shape within 0.1 % of a whole wave now runs that wave's own path; one clip instead of two (the slack keeps
the signal within 1 - gap, so the make-up can't overflow); the level folded into the filter's pass; the stereo
place no longer ramped (the level's ramp fades every note in; only unison moves a voice), which also took the state
from 1636 bytes to 1508.

**Decision.** Gears replaces Sub (the owner: "straight up remove sub"). Its worst case, about 30 % with every feature
on in eight voices, is within the audio's 50 % (system-budget.md) but is most of it: a candidate for the voice budget
to cap.

**Sub removed.** Every user of Sub plays Gears: the OS image, the simulator (`module gears`), the emulator's hello
image (its golden 0x5F887CD0, test_engine_gears.c's), the benchmarks and `jimos-render`. The synth's fast share grows
from 1376 to 1536 bytes (core/os/src/memory.c; the shared pool gives 160). The delay, drive, EQ and reverb tests take
Gears' chords as their input: their hashes are new, their behaviour unchanged (every block size still gives the same
bits). The sessions follow Gears' controls (shape first, so the LFO's first target is the shape; a shift layer, so
help scrolls; ten presets), and their 22 screenshots were looked at one by one. The sound format's frozen example
keeps "org.jimos.sub" as an example id; `restore_quiet`'s saved setup names Sub and still restores (a removed engine
falls back).

**Device check** (for the Platform lane): build the image, `jimos run`; then `jimos do "down c4; wait 800; up c4"` and
`jimos screenshot` on the synth page: the bars read SHAPE 33, CUTOFF 43, DETUNE 27, GRIND 0, crumbs "synth / gears";
`jimos do "turn enc4 20; down c4; wait 1500; up c4"` should sound gritty, and quiet notes sputter. The log's CPU line
with eight notes held should sit near Sub's plus 2 %.

**On the unit (the Platform lane, 2026-12-06).** The page as above, Gears' state in fast memory, 0 late; but
synth/gears read 242 per mille with eight notes held and grind off, against this bench's 151. Not code fetch: with the
data cache on, the same; with Gears' code put in L1 (a diagnostic build, not kept), 236. The bench at the unit's notes
(c4 to c5) and at 16- or 64-frame blocks still said 151-159, so the unit was playing a different sound: a shape near
the saw but not on it. A blend runs two waveforms an oscillator: between saw and square 209, sine and saw 216,
square and pulse 191 (per mille, eight voices). The load-test image's two synth LFOs, whose default target is the
first parameter (Sub's cutoff, now Gears' shape), measure the same 244-246.

**Changed.** A shape within 300 of a whole wave (2.7 % of a span: the bars' 33 is 10650-10977) now plays that wave on
its own path (before: within 11); the two oscillators of a whole wave run in one loop, a blend's apart (in one loop a
blend spills). Simulator, per mille, eight voices: the default 151 -> 141, a blend 209 -> 207, the narrow pulse 191 ->
178, everything on 289 -> 276. The output is the same bits wherever the shape is exact (every golden); the tape
sessions' four screenshots move by a pixel (their shape sits in the new band). `bench_engine` keeps a blend case
(blend8). A blend still costs about 1.45 times a whole wave: two waveforms is the price of the morph.

**Confirmed on the unit (the Platform lane, bd2f330, the data cache on):** the owner's setup, eight notes held:
synth/gears 151 per mille (was 242), 0 late, the whole unit 28 %. The near-saw window was the cause. Open, for the
owner: a synth modulator's default target is the first parameter, now Gears' shape, the one that costs to move.

## E155: The "hang" after switching off was the power switch on battery (2026-12-06, platform lane)

**Seen (SOUND24, the owner's session):** at the next start `crash: no clean restart: hung, or power`, `main loop at
send_page+0x23c, 50 s in`. The run's last lines: `power switch off: standby`, `live: setup saved` (the switch's save),
a pass where the keys took 20 ms (I2C timeouts), nothing after; `SWRST C000` (a watchdog reset) at the next start, the
run's `alive` record intact.

**Tests (the unit):**
- Switched off on battery 20 s, then on: `SWRST 0000`, the log ring new (memory gone): a power-on reset, nothing
  reported. Switching off on battery cuts the power.
- `jimos-os-standbytest` (the switch read off from 10 s, USB in, RAM run): standby's main loop alive every second for
  35 s, then restarted cleanly. Standby doesn't hang.

**Reading:** switched off on battery and on again within moments: the peripherals' power went first (the I2C timeouts;
the codec's, so the audio interrupt that samples `main_pc` stopped: hence `send_page`, the save under way), the core's
sagged without falling to a power-on reset, the core stopped; the watchdog, still counting, restarted it 8 s later
(C000, the memory intact). The watchdog did its job; the drive mounted with ECC failed 0, the setup restored.

**Fixed (`crash.c`):** the switch going off is recorded (`jim_crash_power_off`); a run that stopped within 2 s of it is
logged `crash: the last run ended at the power switch, s N` and not reported as a crash. A hang later in standby (the
main loop's tick goes on, USB in) is still one.

## E156: The data cache on (2026-12-06, platform lane; the owner: "we should do it")

**The manual (PRM rev 2.2 ch. 6; HRM rev 1.2 p3-x, the L1 map; the BF52x anomaly list):** a data cache can only be L1
data bank A's upper 16 KB (0xFF804000, DMC 10) or both banks' (DMC 11). With it on, every data address needs a valid
data CPLB (p6-59) but the scratchpad and the MMRs, which have default descriptors (p6-53); L1 data itself needs one.
Pages on this core: 1 KB, 4 KB, 1 MB, 4 MB (PAGE_SIZE[1:0]). Clearing DMC and setting it again invalidates every
line (p6-43); FLUSHINV invalidates a line. Anomalies: 05000310 (keep 76 bytes free before reserved memory: every bank
ends with more), 05000416 (speculative reads of async FIFOs: none here). The stock application runs DMEM_CONTROL
0x101b (E11) with VisualDSP's CPLB manager loading a table at run time (its disassembly; the table isn't in the image).

**Built:**
- `cache.c`: DMEM_CONTROL 0x101b (the stock value). Data CPLBs: L1 data (4 MB at 0xFF800000, locked, uncached);
  SDRAM's 4 MB pages write-through and cacheable (memory always current: DMA that reads SDRAM can't see a stale copy;
  writes cost what they did), but .persist's (0x02400000: the frame buffer the panel's DMA reads and memory DMA
  writes, the log, the crash record), uncached. 17 descriptors are wanted (16 SDRAM pages and L1), 16 exist: the
  RAM run's staging page (0x02800000, touched only during `jimos run`) is left out, and a miss handler
  (`crash_entry.S`, EXCAUSE 0x26, no stack) loads any SDRAM page into entries 1-15 in turn; anything else goes to the
  crash report as before. Off with the instruction cache at every restart and hand-over.
- DMA that writes SDRAM invalidates the lines after: memory DMA's clears (`bulk.c`; the whole cache past 16 KB) and
  the NAND's page-mode reads (`nand_write.c`). The screen's DMA writes the uncached .persist page.
- Bank A's upper 16 KB held the core's state: the audio path's (`audio.c`'s .bss: the graph, the queue, its buffers,
  4.9 KB) moves to bank A, paid for by its module region (6 KB -> 1.75 KB); the rest (the UI kit's record, the
  shell's state, 6.9 KB) to SDRAM, cached; the 4 KB module region in A2 is gone. Module fast memory 15 KB -> 6.9 KB:
  the multitrack's share no longer fits (the tape's state is in cached SDRAM); the synth's (1536), the drum's and
  the mixer's do. `check_l1.py`: A2 is the cache, nothing may be placed there (op1.ld asserts it).
- A self-test at every start (`os_main.c`): 2 KB of SDRAM written and read through the cache, cleared by memory
  DMA, read again. Logged `dcache: on, DMA coherence ok, dmem 0000101B`. Its negative control (the invalidate after
  memory DMA removed, a RAM run): `DMA coherence FAILED, stale words 512` (that run wrote nothing to the storage).
- The self-test also reads a word of the staging page, in no descriptor: the miss handler loads it and the read
  returns (`a miss handled`). The cascade it starts (each page it displaces misses back in, displacing the next)
  ends once the staging page is displaced: 16 misses, then none (`dmiss 16` at 20, 30, 40 s).
- `jimos-os-nodcache`, `jimos-os-load-nodcache`: the same layout with the cache off, for comparison.

**Measured (the unit, RAM runs):**
- At rest, the owner's setup: 0 data CPLB misses (`dmiss` in the 10 s line), 0 late, all 13 %; the screen's longest
  present 4.4 -> 2.6 ms (its scene 1.6 -> 1.1 ms); the storage mounted in 0.9 s (2.1 s).
- The worst case (E148's setup, Gears as the synth source now, 8 notes, the drum's arpeggiator, the tape playing,
  nine effects, two LFOs): 777 per mille mean, 826 worst, 0 late, every effect running. Against E148 (no cache): the
  reverbs 103/100 -> 73/70, the tape 113 -> 115 with its state in cached SDRAM instead of L1, drumsynth 107 -> 98;
  Gears 246 (Sub was 144: E154's lane is on its mid-shape cost). The same layout with the cache off: 5 late, the
  guard turning effects off: this layout needs the cache.
- The storage: a 1.5 MB random file pushed and pulled with the cache on, identical; pulled again by the no-cache
  build, identical; mounts with ECC failed 0.

**Built, not installed (2026-12-06, overnight):** `SOUND25.OP1` (package sha256 76e0ad9b…, main at bd2f330): SOUND24
plus E155 (the switch, not a hang), E156 (the data cache), Gears in place of Sub (E154, with its near-saw fix: 8
notes 242 -> 151 per mille on the unit). Checked: `check.sh --device --full` (77), 41 sessions, the four nets from
RAM with the cache on (each reported at the next start; the restart from a cache-on image back into SOUND24 clean),
the bursttest with the cache on (20 s, `ppi 00080800` every second, 199 passes a second against 138 without, 0
late), keys and encoders during redraws (E63's case: `ppi 0800`, 0 late), the storage (E156's random file), a 5
minute soak of the image itself (the tape playing, five notes held: 30 windows, 0 late, `dmiss 16` throughout, no
error), the emulator gate. The owner's setup restored afterwards, byte for byte.

## E157: Gears' screen: lines and polygons in core/gfx, the movement drawn once a frame (2026-12-06, gears lane)

**Asked (the owner):** "Start the gear screen FOR SURE": the screen chosen in `tools/mockups/engines.html` ("gears is
perfect"), drawn by Gears on the unit. core/gfx drew only rectangles and text, so the lines and fills came first
(docs/plans/engine-series.md, "What the unit needs to draw these"). core/gfx is the UI kit lane's; no UI kit agent
was running, and the owner asked for the screen, so this lane added them, in a file of their own (`shapes.c`).

**core/gfx: lines and polygons** (`jim/gfx.h`, `core/gfx/src/shapes.c`), coordinates in 1/16 pixel (`JIM_SUB`,
`jim_point`), 32-bit fixed point, no division per pixel:
- `jim_line`, `jim_polyline`: anti-aliased, any width. Along the major axis each column whose centre lies in
  [start, end) gets a box of the line's width (measured square to the line: width x sqrt(1 + slope^2), the root as
  1 + 0.414 slope^2, within 1.8 %); each pixel gets the part of the box inside it, so the coverages sum to the width.
  Half-open, so a polyline's joints aren't drawn twice (tested: a joint at half alpha matches its neighbours).
- `jim_polygon`: any polygon, even-odd, every pixel whose centre is inside; rows in bands of 8, each edge walked once
  a band into its rows' buckets (an add a crossing, not a division), up to 32 crossings a row.
- `jim_blend`: one colour over a pixel at alpha 0..256, all three channels in one 32-bit word.
- `tests/test_gfx_shapes.c`: coverage (a row's centre, a row's edge, 45 degrees covers sqrt 2 a column), joints,
  rectangles exact, a ring's hole, a scene drawn in strips of 7 rows equal to it drawn whole, coordinates far off
  drawing nothing. Host and Blackfin.

**Gears' screen** (`modules/gears/screen.c`), the mockup ported, in fixed point: the plane and screen in 1/16 pixel,
turns as 32-bit phases (the sine table, read without interpolating: 1/512 of a turn is a quarter pixel here).
- **The train:** the driver (14 teeth) and one follower per step of the cutoff (1-6: 10 teeth, then 7), each 0.74
  the last's size; the detune pulls each off the line (asin as a series, |s| <= 0.85). Teeth are the oscillator's
  wave (`tooth()`: the shape's span and morph as the engine plays them; the pulse its width), six points a tooth.
- **Meshing:** at the contact, a follower's phase through its tooth is minus its driver's, so a tip meets a root on
  every wave. Angles chain as -(theta + a) t_a / t_b - theta - 1/2. The driver's spin wraps at 5 turns, where every
  gear is back where it started (5 x 14 / 10 and 5 x 14 / 7 are whole), so it never jumps.
- **Drawing:** back to front; each gear's walls swept down from its top's facing edges a column at a time (exact,
  each pixel once; filling the outline at 2-pixel steps up the extrusion left stripes), the walls' edges (the bottom
  as polyline runs, a vertical where a tooth turns), the top filled black and its rim, the hub, six spokes, the axle.
  Then the sub's ring (shift blue), resonance's rings (shift green), the ghost (white), the grind's ring and sparks
  (orange), and while blue turns a whole wave's name ("saw"; between two, none; shift orange says before or after
  the filter).
- **Turning dims the rest:** a parameter event marks its encoder's part for 24 frames. Several parameters in one
  frame are a sound or preset loading, not a hand: nothing dims. An LFO on a parameter sends events too: while it
  runs, its part stays lit and the rest dim. The host doesn't say which events are a hand's (the module ABI would).
- **It turns with the sound:** `process()` adds the voices' levels (at most 1.5, half a turn a second) to the
  driver's spin once a block (8 adds; `bench_engine` held8 141 per mille, as before). `animating()`: a voice sounding
  or a part dimmed.

**Drawn once a frame, in big memory.** The shell draws in strips of 20 rows (E89), and a gear crosses about three:
drawn in `draw()`, each was placed and outlined again for each. Gears now asks 85 KB of big memory (the art, rows
0-135), draws it in `idle()` (once before each frame) only when the picture changed, and `draw()` copies the strip's
rows. Without big memory it draws in each strip, as before. Motion alone (the spin, the sparks) redraws every other
frame (15 a second); a setting redraws at once. The state grew 24 bytes: 1532 on the unit, inside the synth's 1536.

| Simulator cycles (`bench_shapes`, `bench_os_draw`) | Cycles |
|---|---|
| a line, per pixel of its length, 1.4 px wide, across / at 45 degrees | 217 / 281 |
| a 2-pixel segment (a rim's), a call / one off the strip | 958 / 114 |
| Gears, eight notes, defaults (3 followers): drawn every strip, first version | 4,205,000 a frame |
| the same, after the changes below, every strip | 1,410,000 |
| the same, art in big memory: a frame's mean (idle 540,000, strips 51,500) | 591,000 |
| everything on (6 gears, sub, grind, resonance): every strip / art, mean | 2,361,000 / 955,000 |
| the shell's frame on Gears' page (`bench_os_draw`: the strips, the art copied) | 184,000 (the bars' page: 427,000, E151) |

The first version cost 4.2 M a frame; found by switching parts off one at a time (the profiler wrote no file):
lines 1.04 M, walls 0.42 M (every column of every wall, each strip), the outlines 0.5 M, polygons 0.19 M. Then:
segments rejected before any division (a strip at a time most miss), polylines without a call a segment, walls
swept only in rows the strip holds, the trig a table read, six points a tooth not ten, the art once a frame, motion
at 15 a second. The simulator charges this code 2-3 cycles an instruction (load-use and DAG-register stalls, the
library's division); a column of line costs about 100 cycles before blending, a blended pixel about 45.

**Tests:** `test_engine_gears`'s screen: the art drawn by `idle()` and copied equals the picture drawn in each strip
and drawn whole; nothing below row 136; a golden hash of the screen, everything on (the same bits on the host and the
Blackfin: `0xf90edbb9`); sounding it turns and asks for frames, stopped it settles and stops asking. `bench_shapes`:
the primitives and the screen. `tests/ui/gears.jss`: the screen at the start, the sine named, between two waves (no
name), the square, the filter opened with the sub, grind and resonance, playing; goldens looked at. The screen notes
what it shows for `expect ui` (ui-kit.md): `gears.teeth` (the wave, or "between"), `gears.gears` (how many),
`gears.turning` (the part).

**Other sessions:** shell, sounds, presets, presets_save and controls read the synth page's encoder bars (`expect ui
encoder.enc2`); Gears' page no longer has them, so each turns on settings' "force simple synth view" first (sounds
turns it off again for the drum synth, which draws its own). battery, cpu, m5_pages (the octave pop-up) and
safe_finder show the synth page: their goldens now show the gears, looked at. presets-help and shell-synth-help moved
by their icons' animation phase (the prelude takes time), nothing else.

**Left:** the unit's figure (the Platform lane: the draw and idle pass marks on Gears' page with notes held; the
simulator figure is flat memory, and the art is in SDRAM).

**The encoders reassigned (the owner, 2026-12-06):** blue cutoff, green resonance, white shape, orange sub; with
shift, blue grind, green grind after, white the filter envelope, orange detune (they were shape, cutoff, detune,
grind; sub, resonance, env, grind after). The screen follows the colours: the driver (the wave) white, the followers
(the cutoff) blue, the rings green, the sub's ring and the detune's ghost orange, the grind's ring and sparks blue.
Presets and `tests/ui/data/gears-warm.jsnd` were reordered with the parameters, so they sound as before; a new LFO's
first target is now the cutoff, not the shape (the open question in E154). Sounds saved with Gears before this load
with their values in the old places. Goldens:
- `test_engine_gears`' grind and play modes: unchanged (their events renumbered: the same sound).
- The chords (`GOLDEN_CHORDS` 0x1bd2fa35, the effects' `GOLDEN_GEARS_CHORDS`, `hello.c`): the shared scenario sets
  parameters 1 and 2 by number at 1.5 s and 2.5 s, which were cutoff and detune and are now resonance and shape. The
  render matches the old to 1.5 s, then is a little darker (centroid about 1.1 kHz against 1.4 kHz), no clipping, no
  DC (`audio_stats.py`).
- The screen's hash (0x1a2f9d2d) and the UI goldens: the new colours and the bars' new order, looked at.

## E158: SVG for JimOS's graphics: on the unit, at build time, or as today (2026-12-06, svg lane)

**Asked (the owner):** smooth curves, "stunning visuals", and SVG because it's well known; compare parsing SVG on the
unit (A), converting it at build time (B) and today's procedural drawing (C), with measurements and a recommendation.
The write-up is [docs/plans/svg.md](../plans/svg.md). Research and a prototype only: core/gfx, the ABI and the engines
unchanged.

**The stock subset** (`tools/research/firmware/svg_features.py`, counts only): 61 screens, 9618 shapes, 87 % stroke
only, 1.5 px strokes 85 % of widths, square caps most; path commands M L H V C S Z only (no Q, T or arcs); no
gradients, text, CSS or images; matrix transforms 6, dashes 20, clip paths in one file.

**The prototype** (`bench/svg/`): a signed-area accumulation filler in integers (Q8 coordinates, Q16 coverage,
nonzero, cells for a band of the shape's box in `idle_scratch`'s 12.8 KB), a stroker that emits outlines (miter,
round, bevel joins; butt, round, square caps), cubics flattened to 0.1 px by halving, a scene of shapes named by id
(int16 path words in 1/16 px), and a parser for the subset that builds it. `bench/svg/host.c` renders, compares with
a supersampled reference, emits the scene as a header (option B) and fuzzes the parser.

**Measured** (`bench_svg`, simulator cycles; the unit has run drawing 4-5x these, E151):

| | Cycles |
|---|---|
| a division (C's `/`, a library call) / a multiply | 211 / 7 |
| parsing (option A): the portrait, 26.5 KB of SVG / a byte | 3.45 M / 130 |
| the portrait (106 shapes, 2261 points), new filler / today's lines, whole screen | 6.96 M / 1.87 M |
| the gear / the 20 circles, new / today | 1.87 M / 338 K; 5.98 M / 1.27 M |
| the portrait in 8 strips of 20 rows, new / today | 9.81 M / 2.70 M |
| option B's scene from constants | 6.96 M, the hash of the parsed one |
| the mouth and pupils alone (a Toad frame's moving part), new / today | 103 K / 38 K |

The filler took four rounds, each found with the simulator's instruction trace (`--trace-insn`, PCs to symbols):
21.9 M, then 11.5 M (outlines, not quads and triangles), 8.9 M (a 16-step division with its remainder: GCC had turned
`n - q * d` back into a `%` call, 48 library divisions for one 2-px segment), 7.0 M (gentle vertices meet at the miter
point; the sweep skips untouched groups of 8 cells).

**Quality** (coverage against a 16 x 16 supersampled reference): mean error 0.011-0.037 against today's 0.026-0.113,
worst pixel 0.03-0.19 against 0.15-1.00; today's ink 2-14 % light. Same bits on the host (Clang, arm64) and the
Blackfin: `0x45f1acb8`, `0x708881ca`, `0xd54bddcb`.

**Robustness:** 20,000 mutated portraits parsed and drawn, each part moved and turned at random, under ASan and
UBSan: no fault, no hang. The fuzzer found one real hang first: an edge split at the band's left side ended on it and
was split again for ever (fixed: a split needs both ends strictly across).

**Recommendation** (the owner decides): B. A host converter for the subset, the exact filler and stroker in core/gfx
for art and code alike, a retained scene with a cached static layer, moving parts redrawn by id. Toad's contour
portrait is the first user; Gears stays procedural. Not A: the parser, its pools and its exposure to every byte would
live on the unit, and each load would cost milliseconds.

**Notes for other lanes:** `core/gfx/src/shapes.c` left-shifts negative values (line 253 and others), undefined in
C17 (6.5.7) though right on GCC and Clang; UBSan stops on it (UI kit, Gears).

**Device check for the Platform lane:** run `bench_svg`'s portrait (whole screen, new filler) on the unit and compare
it with 6.96 M; the art in SDRAM, the cells in `idle_scratch`. Expected 28-35 M by E151's ratio.

## E159: Disk mode: the storage's files on a computer, as a FAT disk (2026-12-06, platform lane; the owner: "disk mode it is! plan and execute")

**The manual:** the OP-1 guide v2.2 §13.5 (p. 40): COM's T3, DISK: "your OP-1 will turn into a storage device. it
will show up on your computer's desktop". The ADSP-BF52x HRM ch. 26: endpoint FIFO sizes (Table 26-1, p. 26-7:
endpoints 1-4 have 128 bytes each way, so 64-byte packets are double-buffered), the peripheral TXCSR/RXCSR bits
(pp. 26-116 to 26-124: SENDSTALL, CLEAR_DATATOGGLE, FLUSHFIFO), endpoint 2's registers (p. 26-137), USB_GLOBAL_CTL's
EP2 enables (p. 26-96). USB Mass Storage Class Bulk-Only Transport 1.0 (the CBW/CSW, the class requests), SPC-2 and
SBC-2 (the commands), Microsoft's FAT specification 1.03 (FAT16, long names, short names and their checksum).

**Built** ([docs/plans/disk-mode.md](../plans/disk-mode.md)):
- The filesystem's rename and mkdir (`yaffs_fs.c`): a header rewritten, a file replaced removed after (a cut between
  keeps the newer header, as a write's rename does); `test_yaffs` cuts the power at every flash operation of a rename
  over a file and of a folder move: the old pair or the new, never neither.
- `disk.c`: the filesystem as a FAT16 volume, made up when disk mode starts (a snapshot of every file and folder);
  reads of a file's clusters read the file; the boot sector, FATs and root in memory; directories generated when read.
  The computer's writes go to a spool (1 MB segments written as hidden files) and a cluster map. At the eject, the
  commit: the volume parsed, each file matched to the snapshot by its clusters (untouched: kept, or renamed: one
  header), the rest written into a staging folder, then moved files set aside, what is gone removed, folders made,
  everything renamed into place, the spool and staging removed. The computer's metadata is never kept; TE-BOOT's files
  are never shown. Room offered: the free space less the reserve and 2 MB, halved (the spool, then the copy); the
  clusters past it marked bad. A volume `/.metadata_never_index` and `/.fseventsd/no_log`, shown only: see below.
- `disk_scsi.c`: the SCSI commands; `usb.c`: a second configuration (the vendor interface kept, mass storage on
  endpoint 2), the bulk-only transport (no endpoint stalled: what a command lacks is padded, the residue says so),
  GET MAX LUN, the reset, CLEAR_FEATURE's toggle; switching reconnects without blocking (200 ms off, then on).
  `disk_mode.c`: started by the core, the storage's writes held, USB served 10 ms of each pass, saved at the eject.
  Its 2.1 MB of memory: `.disk`, 3 MB at 0x02900000 (unused till now, past the RAM run's 1 MB staging).
- The core: T3 on the storage page (the guide's DISK key); the disk page takes every key (nothing plays, nothing
  records); a mode key leaves, asking first if the computer hasn't ejected; the setup saved before.
- L1: all of it in SDRAM (op1.ld); `usb.c`'s state moved to SDRAM too: bank A 1380 bytes free (was 352).

**Tests:** `test_disk` (a FAT16 writer of the test's own: new files and folders, a rename, a move, a swap, an edit in
place, a delete, a folder renamed, metadata; the sectors back in four orders; the filesystem then holds exactly the
volume's files, after a remount too; the SCSI commands). `tools/disk_mac_test.sh`: macOS's own FAT driver over the
volume (`hdiutil`, a mount point in a temporary folder): `fsck_msdos` clean before, after a session (copies, a rename,
a move, a swap, an edit in place, an append, a delete, a folder renamed) and on the next session's volume; the
filesystem holds exactly what macOS showed. On the way: macOS's FAT driver can't find a non-ASCII name by its composed
spelling after a walk opened it by its listed (decomposed) one, on a volume it made itself too.
`scripts/emu-yaffs-write.sh`: TE-BOOT in op1emu over a drive with disk mode's renames, a folder moved and one made.

**On the unit (from RAM; the owner's files backed up first, `jimos backup`, 208 files, 46 MB):**
- Started in 1.0 s (the snapshot: 255 files and folders); the Mac mounted JIMOS (462 MB, 138 MB free offered).
- Every file read back through the disk and compared with the backup by SHA-256: identical (0.7 MB/s, full speed).
- A folder made, a 3 MB file and a small one copied in, one renamed; ejected: `saved: written 2, renamed 0, removed 0,
  folders made 1, errors 0`; both pulled back (`jimos pull`): their SHA-256 the originals'.
- **Spotlight:** the first session's mount had macOS index the volume: 20 MB of `.Spotlight-V100` into the spool in a
  minute, and its indexer held the eject up (`diskutil eject`: dissented by mds_stores). Fixed: the volume shows
  `/.metadata_never_index` and `/.fseventsd/no_log` (never on the NAND). The second session: 0 KB written at mount.
- The second session: the two files deleted from the Mac; the whole disk compared with the backup again: identical
  (the test folder aside); ejected: `removed 2, errors 0, saving took ms 109`. The empty test folder removed after
  (`jimos rm`); the drive is as it was.
- Audio through both sessions: 0 late, the CPU as before (145/153 per mille); the data cache's misses 17 (one more
  than at rest: the disk's page loaded once), so no thrashing.

**Open:** a release (the owner's use first); faster transfers (USB DMA, high speed); folders deleted from the Mac's
top level by a person (the safety check here stops an agent's `rm -rf` there, rightly).

**Released, not installed (2026-12-06):** `SOUND26.OP1` (package sha256 4722322b…, main at c039741): SOUND25, disk
mode (E159) and the gears lane's latest (Gears' encoders filter first, its screen turning 2.5x faster, no factory
presets while prototyped). Checks: `check.sh --device --full` and the 43 UI sessions; the four nets from RAM (hang,
NMI, crash, stall: each restarted by itself and was reported at the next boot); the bursttest (20 lines,
`ppi 00080800` each, 195 passes a second while the log wasn't read over USB, 0 late); a dry run from RAM (mounted in
0.94 s, the setup restored, the cache's self-test ok, 0 late); the emulator gate.

## E160: The screen drawn whole, not in strips: what the strips cost, and a plan (2026-12-06, svg lane)

**Asked (the owner):** whether drawing in 20-row strips and copying only changed blocks still fits the graphics JimOS
wants (Gears, Belt, Toad, SVG art), given that Gears already works round it and the tape and sampler "have always
been a little bit choppy". The plan is [docs/plans/display.md](../plans/display.md); the owner approved its direction
and the module ABI's change.

**Read:** `hal_op1.c` (`present_rows`), `op1_display.c`, `os.c`'s frame clock and regions, `module.h`, every module's
`draw()`, E40, E41, E87, E89, E103, E151, E156. The strips answered E40 (the core's SDRAM traffic shifting the
picture) and E87 (tiles walking the scene 50 times). E103 and E156 have since fixed the first at its root.

**Measured** (`bench/bench_os_frame.c`, simulator cycles a frame; no cache or SDRAM model, so the walks' cost only):

| Page | 8 strips | Whole | |
|---|---|---|---|
| Gears (its art copied) | 202 K | 126 K | 1.6x |
| the tape with a take, stopped or rolling | 1,077 K | 323 K | 3.3x |
| the mixer | 523 K | 193 K | 2.7x |
| the drum synth, two keys held | 726 K | 378 K | 1.9x |

**Found in the code:** over a dozen hand-written row tests in six modules (Gears, the tape, the sampler, the drum
sampler, the recorder, the library); Gears' 85 KB art buffer and its copy; one panel frame, read by the panel while
blocks are copied into it; `draw()` reading the module's state 8 times a frame while the audio interrupt writes it;
`module.h` silent on all of it; the simulator drawing whole, so its goldens never show the unit's way.

**Not found:** the Gears display bugs the owner sees when turning encoders. Each encoder turned in the simulator drew
clean pictures.

**Device check for the Platform lane (display.md, stage 0):** on the shell's synth page, Gears with 8 notes, the tape
rolling with takes, the sampler with a sample and notes held, and the mixer: a present's time, its drawing share,
blocks copied, and the gap between frames (shortest, mean, longest over 10 s); then the same from a diagnostic image
that draws once into a canvas in cached SDRAM. The gate: no slower on the shell's page at rest, faster on the tape,
the mixer and Gears, 0 late, no PPI underrun.

**Stage 0 on the unit (2026-12-06, platform lane): the gate failed; whole-screen drawing in SDRAM is slower than the
strips on every page.** From RAM, the owner's setup; each page held 20 s; a new 10 s line (`display: frames N,
present mean, draw mean, blocks mean, gap min/mean/max`) counts every present. Milliseconds a frame, the whole
present / its drawing:

| Page | Strips (today) | Whole, blocks from SDRAM | Whole, strips through L1 | Whole, write-back page |
|---|---|---|---|---|
| Gears, 8 notes (the CPU at 50 %) | 6.4 / 3.1 | 21.5 / 9.1 | 16.5 / 9.1 | 24.1 / 16.9 |
| the tape rolling, a take | 7.9 / 5.5 | 16.1 / 4.1 | 8.5 / 4.2 | 15.8 / 10.9 |
| the synth page, a full redraw (drawing only) | 4.5 | 5.1 | 5.4 | 10.8 |
| the mixer, a full redraw (drawing only) | 1.2 | 2.9 | 3.3 | 8.6 |
| the drum sampler, a full redraw (drawing only) | 5.8 | 5.9 | 6.7 | 9.6 |

- **The walks' saving is real but small on the unit:** the tape's drawing 5.5 ms -> 4.1 ms, where the simulator's
  cycles said 3.3x. Pixels written to SDRAM cost what the seven walks saved; pages that are mostly fills (the mixer,
  the shell) get slower.
- **Reading the picture back costs more than the saving:** checksums and memory DMA's copies from an SDRAM canvas, 12
  ms a frame against 2.4 ms from L1 (DMA from SDRAM to SDRAM, E152's slow kind). Each strip pulled through L1 first
  (a read through the 16 KB cache, 102 KB a frame): 4.3 ms, still 1.9 ms more than today.
- **Write-back is worse, not better** (the staging page's descriptor without CPLB_WT; PRM rev 2.2 ch. 6, "Cache Write
  Method"): a write miss fetches the line, then the victim is written: two bursts a line where write-through makes
  plain writes. Removed again (the miss handler is as it was).
- **Gears** is slower everywhere because `draw()` copies its 85 KB of art from SDRAM into an SDRAM canvas; drawing
  straight into the canvas wasn't tried (it can't beat the tape's result).
- Audio 0 late and `ppi 0800` in every run; nothing shifted.
- **The frame gaps are already even with the strips:** 31/33/37 ms (shortest/mean/longest) with the tape rolling,
  30/33/36 with Gears turning. So the tape's choppiness isn't uneven or slow frames (display.md's hypothesis 2): what
  is left is whole-pixel steps (1.2 pixels a frame) and half-drawn frames (hypotheses 3 and 4).
- Kept: the frames line in every image; `jimos-os-whole` (the through-L1 variant) to measure against.

## E161: The sampler plays the shared voice: T2's envelope and play mode; its regions zoom while edited (2026-12-06, sampler-voice lane)

**Asked (the owner, 2026-12-06):** every synth has an envelope in T2, the sampler too; and while a region's start or
end is turned, the waveform zooms in on it (coarse: the region; shift: much closer, on the point), easing back when
editing stops. The drum sampler gets the same zoom from the same spec (E162); the two lanes agreed the numbers.

**Which synths had T2:** every `JIM_MODULE_SYNTH` on the synth channel (gears, belt, toad, sine) set `JIM_FLAG_VOICE`
already; the sampler (`org.jimos.sampler`) was the one without, playing a fixed 2 ms up, 60 ms down envelope. The
drum channel's (drumsynth, drumsampler) are E163's. The core needed no change: T2, its hint, the bank's events and
its place in a sound all follow the flag (`os.c`, `sound.c`).

**Built (`modules/sampler` only):**
- `JIM_FLAG_VOICE`, a `jim_voices` in the state, NOTE_ON/OFF, VOICE, BEND and STOP through it, as sine and gears.
  The shared voice ticks every 32 frames on an absolute grid; the reader's gain ramps in two 16-frame steps a tick
  (the envelope's level interpolated, the ONCE region's 64-frame end fade and the restart fade a step at a time).
  The reader's speed comes from the shared voice's pitch (`at`, 1/256 semitone, glide, bend and unison detune in
  it) as cents, plus the sampler's tune; the direction is kept, so ping-pong and reverse survive a retune.
- A gate that opens (`JIM_VOICE_TRIGGERED`: a new note, mono's retrigger, a voice taken back or stolen) plays the
  region from its start again; legato only retunes. A voice still audible then fades to 0 over one 16-frame step
  first (`restart`), so the jump never clicks: at most 32 frames (0.7 ms) late. Without it a mono retrigger's step
  was 0x60000000; with it under 0x05000000 (`test_voice_modes`, `test_voice_steal` fail with the fade taken out).
- STOP now releases (the shared voice's meaning, as every synth); recording's start still cuts every voice.
- An `awake` mask: the voices to tick and render. With none, process() only moves the grid and the bend.
- The auto-zoom: `process()` counts the frames it hears (a module has no other clock); a turn of start or end
  notes which and when, any other turn, tap or key ends it. `idle()` eases the view (half the distance per 1470
  frames heard, landing within a frame a column) towards: coarse, the region at 70 % of the width; fine, max(region /
  16, 441 frames) centred on the point; or, 66 150 frames (1.5 s) after the last turn, the whole sample. It works
  each column's highest and lowest sample out (from the peak bytes where a column spans 256 frames or more, from the
  samples below that), now signed, so a zoomed-in sine shows its shape. `animating()` holds while zoomed or easing.
  `expect ui` sees `sampler.view` and `sampler.zoom`.
- The frame-to-x mapping is linear over the view (the old one divided by a rounded-up frames-a-pixel, so a whole
  recording stopped short of the end marker; now it reaches it).

**Tests:** `tests/test_sampler.c`: the descriptor's flag; the state within the synth source's 1536-byte share; the
default bank (a held note decays towards 70 %, rings through a 1.7 s release, then ends; a slow attack); mono
restarts the region without a click, legato doesn't restart it, unison sounds four voices; a ninth note steals
without a click; full bend at a 12-semitone range plays an octave up; the zoom (coarse and fine targets exactly,
held until 1.5 s, eased back, ended at once by another control). The region tests set an organ-like bank (1 ms,
full sustain, 5 ms). `tests/ui/sampler.jss`: T2 on the sampler (the bank's page, its release turned to 5 ms), the
coarse and fine zoom and the return.

**Golden hash** `0x5d9a9111` -> `0xc87c031d`: the sound is the shared voice's now (the bank's starting envelope, and
the session adds release, mono, glide, a retrigger and a bend). Rendered and checked (`audio_stats.py`): no clipping,
DC -63 dB; the largest sample steps are the recorded input's own clicks (every 1000 frames, transposed), none at the
events. Block sizes 1, 7, 32, 64 and 128 give the same hash.

**Goldens (looked at):** `sampler-sound`, `sampler-recorded`, `library-sampler`: the waveform now reaches the end
marker (the linear mapping), heights a pixel different (signed high and low). `sampler-edited`: no playhead (T2's
5 ms release had ended it when drawn; the old 60 ms hadn't). `sampler-help`: "2 voice" in the T keys. New:
`sampler-voice` (T2 on the sampler), `sampler-zoom` (the region at 70 %), `sampler-zoom-fine` (1009 frames, a sixteenth of the region,
about the end: the samples' shape).

**State:** 1344 bytes on the Blackfin (808 before; the shared voice is 436): within the synth source's 1536.
docs/memory.md's table (and `memory.c`'s comment) still say 800: the platform lane's to update.

**CPU** (`bench/bench_sampler.c`, simulator cycles a 32-frame block, an instruction-level estimate: no cache, SDRAM
or stall model; the reads are SDRAM on the unit):

| | before | after | ‰ after |
|---|---|---|---|
| idle (a sample, no notes) | 354 | 280 | 0 |
| recording | 3031 | 2963 | 10 |
| one voice | 2727 | 3526 | 12 |
| four voices | 8046 | 10023 | 34 |
| eight voices | 15141 | 18677 | 64 |

About 25 cycles a voice a frame more than before (the envelope's decay, the pitch, the 32-frame tick's
interpolation): the shared voice's price, as in sine and gears.

**For later (not done, both lanes agreed):** a min/max-over-frames routine in `jim/dsp/sample.h` that both samplers'
screens would call; each lane has its own copy for now.

**Device check for the Platform lane:** the sampler with a sample (the library's), on the synth channel.
1. T2: the voice page shows; turn its release to 5.0 ms and back; play c4: the envelope follows; shift + T2 page's
   play mode mono, hold c4 and tap d4 repeatedly: the sample restarts from its start each time with no click.
2. The zoom: turn blue a few detents: the view closes in on the region within about 0.3 s; hold shift and turn green
   one detent: the view closes on the end point (10 ms or a sixteenth of the region); stop: about 1.5 s later it
   eases back to the whole sample. The picture should stay clean (no tearing between strips while easing).
3. The cost: the log's per-module CPU with eight notes held (about 64 ‰ in the simulator, more on the unit: the
   reads are SDRAM), 0 late; and the main loop's pass time while zoomed where a column is just under 256 frames
   (a coarse zoom on a region of about 0.65 s: up to 41 000 sample reads a frame in idle()).

## E162: The drum sampler: regions zoom while edited, and cut at hits as a mode with its sensitivity

**Asked (the owner, 2026-12-06):** the kit page's waveform zooms on the part while its in or out point is turned, finer
with shift, and eases back when editing stops; "cut at hits" becomes a page with a sensitivity, showing the slices it
would make before they are applied. Simulator and host only (drumsampler-ui lane); the unit's check is the Platform
lane's.

**What was built** (modules/drumsampler; docs/plans/m5-sampler.md, the drum sampler):
- **The zoom.** A coarse turn of green or white: the part filling 70% of the width; shift's fine turn: max(part / 16,
  10 ms) around the point moved; both kept inside the recording. 1.5 s without such a turn, another control, another
  key or the cut page: back to the whole. The view halves its way every 33 ms of audio time, starting at once, and snaps
  within width / 160 frames: the numbers agreed with the sampler-voice lane (E161), so both samplers feel the same. The
  module's clock is its audio frames (`now += frames` in process(), as the tape counts its pop-up); `animating()` holds
  frames coming while zoomed or easing. A thin line at the top shows where the view lies in the whole.
- **The waveform drawn from the samples where it must be.** `idle()` works out a column a pixel for the view: from the
  peak bytes where a column spans 256 frames or more, else the highest and lowest sample of the column. The strips'
  draw() reads only those (no SDRAM reads per strip). A short recording's overview now comes from the samples too (a
  0.6 s one is 87 frames a column), so its goldens show the real waveform, not peaks.
- **The cut page.** Shift + orange click opens it; orange alone turns (1-9); the lines and the count follow as it turns
  (`idle()`, from the peaks); a key plays the slice it would get; an orange click applies, a blue click, shift + orange
  click or mic cancels (the confirm pop-up's pair: orange does, blue keeps). Sensitivity 5 is the old rule exactly
  (`16 x peak > 32 x before` is `peak >= 2 x before + 1`; `loudest x 32 / 256` is `loudest / 8`), so the old test's six
  clicks still come out the same. Each step changes the rise (+12 to +2 dB) and the floor (-6 to -30 dB). Saved with
  the sound: state version 2, in what was a spare byte (version 1 loads at 5).

**Results (simulator, host):**
- tests/test_drumsampler.c: the old cut at the default (six clicks, six parts); clicks 6 dB apart found as 2, 3, 4, 5, 6, 5
  and 2 at sensitivities 1, 3, 5, 7, 9, 8 and 1; other encoders inert on the page; a key previews its slice; cancel, shift
  + orange click and mic leave the kit unchanged; apply cycles the keys through five; saved and loaded (versions 2 and
  1). The zoom: the coarse width 10/7 of the part centred on it, the fine 441 frames centred on the in point, then
  the out point; back to the whole 1.5 s after; at once (eased) on another control or key; the same key keeps it.
- Sessions: tests/ui/drumsampler_zoom.jss (coarse, fine, a fine move, back, another key),
  tests/ui/drumsampler_cut.jss (four_hits.wav, four bursts at 0, -9, -21 and -27 dB: 1, 2, 3 and 4 hits at sensitivities
  1, 5, 7 and 9; preview, help, cancel, apply), drumsampler.jss (the cut page, apply, cancel, mic). 45 of 45 sessions pass.
- The audio golden hash is unchanged (0x682d0fa9): process() only counts frames.
- Goldens: drumsampler-kit, -edited and -recorded changed (the overview from the samples; -edited now taken after the
  zoom has eased back); drumsampler-help changed only in the icons' animation phase (the session's timing). New:
  drumsampler-cut, -cut-9, -cut-help, -zoom-coarse, -zoom-fine, -zoom-fine-moved, -zoom-back.
- State (Blackfin): 1084 before E162, 972 after it, inside the drum source's fast share of 1120 (docs/memory.md) with
  148 bytes to spare. The first version kept the columns, the cut's slices and the kept points in the state, 1896
  bytes, which would have run the voices from SDRAM. They are only touched by idle(), draw() and the cut page's
  events, so they live in bulk after the peaks (about 870 bytes more of it). A test checks that the state fits 1120.
- `drumsampler.view` records "whole" or "a s - b s", as the sampler's `sampler.view` does.

**For the unit (Platform lane):** the zoom's feel at 30 frames a second, and draw/idle time while zoomed or easing. At
the worst a column is 255 frames, so idle() reads about 78 K samples from SDRAM a frame while the view moves (once
per view; nothing while still). Check that the frames line (E160) stays within budget and that the picture stays
steady. Also check the cut page on a real drum loop: is 5 still a good default?

## E164: One draw a frame, written down and played into the strips (2026-12-06, platform lane)

**Asked (the owner):** after a look at how others draw (below), "one draw per frame makes SO MUCH more sense, then
the core basically handles the 'how' right?" The screen should be "effecient, simple, and support beautiful line
drawing images" (display.md).

**What others do** (read 2026-12-06): an immediate-mode draw callback is the norm (Pebble OS's `GContext` in a layer's
update proc, Flipper Zero's canvas, monome norns' cairo paths, u8g2); a whole framebuffer where RAM allows (Flipper,
Pebble, norns, u8g2's `F` buffers). Drawing a frame in pieces is done as a RAM saver: u8g2's page loop calls the
picture once a page ("all graphics commands have to appear within the loop body"), LVGL's partial mode renders a
screen in chunks but clips inside the library, so an app never sees them. None of them makes the app's draw code know
about the pieces, as JimOS's strips did (`jim_canvas_rows`, E87, E110). Vector art compiled ahead of time to a list of
commands: Pebble's draw commands (PDC), as svg.md plans. Anti-aliased strokes from sub-pixel points (Pebble: 1/8 px).
Sources: lvgl.io/docs (display setup, refreshing), github.com/olikraus/u8g2/wiki, github.com/google/pebble
(`src/fw/applib/graphics`), monome.org/docs/norns/api/modules/screen.html, github.com/flipperdevices/flipperzero-firmware
(`applications/services/gui`), github.com/laamaa/m8c (`src/command.c`).

**Built:** `jim_list` in core/gfx (`list.c`). A canvas may carry a list: then the drawing calls (`jim_fill`,
`jim_text`, `jim_line`, `jim_polyline`, `jim_polygon`, the new `jim_image`) write themselves down as words, with the
rows each can touch, instead of drawing; `jim_list_play` draws them into any canvas, skipping a call whose rows aren't
in it with two comparisons. Gears' two places that wrote pixels themselves now go through `jim_image` and `jim_fill`
when the canvas is a list. Nothing else in a module changed.

**Simulator** (`bench_os_frame`, cycles a frame, a full redraw; the list played whole matches the scene drawn whole,
0 pixels differing, every page):

| Page | 8 strips (today) | Whole | List: written once, played 8 times | List / strips | Calls, bytes |
|---|---|---|---|---|---|
| Gears (art copied) | 201 K | 125 K | 149 K (writing 9-19 K) | 74 % | 8, 136 |
| the tape, a take, rolling | 1,079 K | 326 K | 508 K (writing 286 K) | 47 % | 329, 4.7 KB |
| the mixer | 524 K | 195 K | 243 K (writing 50 K) | 46 % | 48, 722 |
| the drum synth, two keys | 733 K | 389 K | 463 K (writing 103 K) | 63 % | 56, 948 |

**On the unit** (`jimos-os-list`, from RAM, the owner's setup, `/tmp/e160/measure.sh`; the list in cached SDRAM,
16 KB; the strips in L1 as today). Milliseconds a frame, the whole present / its drawing, mean over 10 s:

| Page | Strips (E160) | List |
|---|---|---|
| the tape rolling, a take | 7.9 / 5.5 | 5.1 / 2.8 |
| Gears, 8 notes | 6.4 / 3.1 | 4.8 / 2.4 |

- **The list is faster on the unit too:** the tape's drawing halves, its present is 35 % shorter. Audio 0 late,
  `ppi 0800`, gaps 30/33/34 ms.
- The list is small (4.7 KB at most) and read through the data cache; the pixels stay in L1. That is why this works
  where E160's whole canvas in SDRAM didn't.
- After the run the unit restarted into its installed SOUND26; its saved setup differed from the morning's copy in
  four of Gears' values (set to full and zero: encoder turns; the script turns none). Left as found.

**Next (display.md):** the core draws through the list on the unit (one `draw()` a frame, state read once, the row
tests in modules no longer needed); the simulator plays the list too, so goldens are the unit's frames.

**In use (2026-12-06, the same day):** the list is how every frame is drawn, on the unit and in the simulator (which
now plays it into 20-row strips as the unit does): every simulator session and golden passed unchanged. A list that
overflows its 32 KB falls back to drawing the scene into each strip. `jimos-os-list` and E160's `jimos-os-whole` are
gone. `module.h` says it at `draw`: called once a frame with the whole screen; draw through the drawing calls only.

## E163: The drum channel's dynamic envelope on T2 (2026-12-06, drum-envelope lane; the owner: "create a drum envelope like the original firmware does")

**Asked:** drum mode's T2 as the OP-1 guide v2.2 has it (6.1 and 6.4, PDF pp. 13-14): "set the attack level with blue
encoder, mid part level with green encoder, release level with [white] encoder and use the orange encoder to adjust
the region", drawn as a rise to a plateau between two lines and a fall to the end. The plan:
[docs/plans/drum-envelope.md](../plans/drum-envelope.md). Simulator and host only; no unit.

**Built, as the synth's T2 was (m5-voice.md):** the host keeps the drum channel's four settings and the engine applies
them in its own per-voice gain.
- **ABI 7 amendment:** `JIM_FLAG_DRUM_ENV` (0x100) in `jim/module.h`: a drum source taking the envelope. The settings go
  to it as `JIM_EVENT_VOICE`, params 0-3 (all four when it is put, each again when turned). Never with `JIM_FLAG_VOICE`
  (the host takes that first). The drumsynth and the drum sampler set it.
- **The semantics** (`jim/dsp/drum_env.h`, `core/dsp/src/drum_env.c`): over a hit, attack level at the start, a
  (1 - u)^2 curve to the middle level, held over a plateau a third of the hit long, a (1 - u)^2 curve to the release
  level at the end, held after it. **Region** moves the plateau: it starts at region x 2/3 of the hit (50: the middle
  third, as drawn). Q16 positions, Q32 phase stepped per control tick (16 frames in both engines), one 32-bit multiply
  and three 16x16 a tick; the engine ramps its gain to `target x level` over the tick as it already did. The hit's
  length: the drum sampler's part at its playback rate (one pass); the drumsynth's decay time (T60).
- **Transparent by default:** levels at 100 % make the shape flat and the engines skip the multiply: the golden hashes
  (drumsynth `0x1b32c955`, drum sampler `0x682d0fa9`) are unchanged, and `test_drum_env` checks the initial settings
  sent give the same bits as none.
- **The host:** `os.drum_env[4]` beside the voice banks; T2 in drum mode opens the page for a flagged source; help's
  T-key row says "2: envelope" (the drumsynth's and drum sampler's help goldens changed for that alone); the bank is
  kept with the sound (a `DENV` chunk: u8 count 4, four q15; older readers skip it) and in the live setup's signature;
  an engine change keeps it.
- **The page** (`core/os/src/drum_env_page.c`, our own drawing): the curve as the engine computes it, rise in blue,
  plateau in green between orange region lines, fall in white; values "100%", region as the plateau's span "33-67%".
  Shift does nothing on it.

**Tests:** `test_drum_env` (host and Blackfin simulator): the level against a 64-bit reference for every region with
random levels and phases (31,616 values, bit-exact), within 2.5 Q15 steps of the exact curve; the ends; monotone
segments; the step against its 64-bit definition (2,000 lengths and ticks) and where a hit ends; both engines:
unchanged by the initial settings, block-size invariant (1, 7, 32, 64) with a shape, and shapes measured (an attack of
0 starts at under 1/16 of the flat level, a release of 0 ends under 1/8 and silent after the hit). `test_sound_format`:
the `DENV` round trip and a bad count refused. `tests/ui/drum_env.jss`: the page, the four encoders, help, the
envelope kept across a change to the drum sampler; goldens `drum-env-flat`, `-shaped`, `-help` looked at.

**Rendered** (the simulator's `--wav`, the kick, `tools/audio_stats.py`): flat peaks -6.3 / -21.3 / -54.2 dB in the
0, 0.25, 0.5 s windows; attack 0 and release 0: -8.0 / -14.9 / -66.8 (the click softened, the body held, the tail
gone); middle 20 % with the region early: -9.7 / -27.6 / -48.0 (the windows a few tens of ms later: the turns came
first). No clipping, no DC.

**Cost** (`bench_drumsynth`, `bench_sampler`; simulator cycles, 32-frame blocks, eight voices; an estimate, compiled
code):

| | before | flat (initial) | shaped |
|---|---|---|---|
| drumsynth, eight voices | 37,183 | 37,671 (+1.3 %) | 38,729 (+4.2 %, 0.5 % of the budget) |
| drum sampler, eight voices | 15,985 | 16,345 (+2.3 %) | 17,450 (+9.2 %, 0.5 % of the budget) |

A hit adds two divisions (three in the drum sampler), about 600 cycles at note-on; a turn two. State: 8 bytes a voice
and 20 for the shape: the drum role's fast share 1120 -> 1216 bytes (memory.c, docs/memory.md).

**Uncertain:** the guide gives no curves or ranges and doesn't say what "region" does; region moving a fixed-width
plateau, the (1 - u)^2 curves, linear levels and the drumsynth's hit length (T60) are our choices.

**Device check (Platform lane):** `jimos do "press drum; press t2; turn enc1 -100; turn enc3 -100; press f3"`, a
screenshot (the curve from the bottom left up to the plateau and down to the bottom right; values 0%, 100%, 0%,
33-67%), and by ear: the kick's click softened and its tail cut. `turn enc1 100; turn enc3 100`: the kick as before.
The log: no "late", and the drum source "(state fast)" after a restart.

## E165: Line art: a path API on the exact-area filler (2026-12-06, path-api helper of the platform lane)

**Asked (the owner):** "simple, fast, efficient display code that makes it possible for developers to easily create
beautiful and interactive visuals in the style of TE OP-1": thin anti-aliased line art. svg.md's stage 1.

**Built:** `jim/path.h` and `core/gfx/src/path.c`, monome norns' screen calls in JimOS's units: a path built in the
caller's words (`jim_move`, `jim_line_to`, `jim_curve_to`, `jim_arc`, `jim_close`, `jim_circle`, `jim_rect_path`
with a corner radius), then `jim_stroke` (a `jim_style`: width, cap, join, colour, alpha; `JIM_STYLE(colour)` is the
house style, 1.5 px, butt, miter) or `jim_fill_path` (nonzero). The filler, stroker and flattening are E158's
prototype (`bench/svg/raster.c`, left in place for `bench_svg`) with three changes:
- **Strips equal whole.** The prototype clipped an edge at a band's top with a division, so the x where it crossed
  each later row depended on where the band began. Now each row boundary's x is `x0 + floor((Y - y0) dx / dy)` of the
  edge itself, stepped with a remainder from the first boundary in the band: a row's piece is the same in any band
  or strip. The slope used for a piece's split across columns is the whole edge's, for the same reason.
- **Its own cells:** one static buffer (`JIM_PATH_CELLS`, 4096 cells, 16 KB, and 768 bytes of row state) in core/gfx's
  `.bss`, which `op1.ld` puts in cached SDRAM (`.sdram_bss`, at 0x02000000 in the image). No caller scratch. Main
  loop only. No switch in path.c (a jump table is read-only data, which goes to L1 bank B for core/gfx).
- **Widths to 16 px** (the prototype stopped at 8): round parts in steps of 45, 22.5 or 11.25 degrees by width, and
  the gentle-vertex division's operands scaled so its divisor stays under 2^16.
- Arcs become cubics of at most a quarter turn (control at 4/3 tan(angle/4) of the radius), from a Q15 sine (a Taylor
  polynomial to x^9, no table: no read-only data). A point beyond 1024 px or a path out of words spoils it
  (`p.bad`): nothing is drawn.
- **Lists:** a path on a list canvas is one `L_PATH` call (style, box, the words), its rows from its box widened by the
  stroke (twice the width with miter joins). `jim_list_play` strokes or fills it into the strip's canvas.

**Tests** (`tests/test_gfx_path.c`, host and Blackfin): a square on pixel edges lights exactly its pixels, half a
pixel over its edges are half; rectangles', a triangle's and a ring's ink is their area within 1-2 %; a 1-px stroke
on a row's centre lights that row only; caps reach where they should; miter, round and bevel joins (the bevel cuts
the corner, round between); a 1.5-px line at 45 degrees and a circle r 12 have ink = length x width within 2 %;
degenerate input (lone points, zero-length segments, repeated closes, r 0, too far, out of words) draws nothing;
random paths (500 on the host, 20 in the simulator: far points, widths to 18 px, arcs past a turn) don't crash and
leave the cells clean. An OP-1-style screen (two knobs, a 14-tooth gear with a hole, an envelope in a rounded frame,
a filled wave, a zig-zag) is drawn directly, through a list played whole, played into strips of 20 and of 7 rows,
and drawn directly into those strips: the same pixels each way, hash 0xcfc5630a on the host and the Blackfin.
`JIM_PATH_PPM=out.ppm build/host/tests/test_gfx_path` writes it to look at; looked at, 5-8x: smooth arcs, round caps,
the hole, joins clean.

**Simulator** (`bench/bench_path.c`, cycles a call; instruction-level, no cache or SDRAM model; drawing has run 4-5x
these on the unit, E151). Whole: drawn directly into a 320x160 canvas. Strips: written into a list and played into
8 strips of 20 rows, the writing included.

| | Whole | 8 strips via a list |
|---|---|---|
| `jim_line` 100 px, 1.5 px (today's) | 20.0 K | 42.5 K |
| stroke 100 px, 1.5 px | 44.0 K | 52.9 K |
| circle r 12, 1.5 px | 140 K | 232 K |
| disc r 12, filled | 67.3 K | 92.6 K |
| dot r 2, filled | 18.7 K | 20.3 K |
| gear, 14 teeth, r 64, 1.5 px, round joins | 1.48 M | 1.94 M |
| the same gear, filled | 760 K | 832 K |

The cells' size (the gear outlined, whole / strips): 1024 cells 3.76 M / 4.07 M; 2048 2.24 M / 2.86 M; **4096
1.48 M / 1.94 M**; 6656 (a full-width strip in one band) 1.17 M / 1.95 M; 12800 the same. A band too short re-walks
the path (flattening and the stroker's square root and divisions a segment) once a band; 4096 cells hold any shape up
to 202 px wide in one band of a 20-row strip, which is what the unit draws.

**What it means:** quality is E158's (a third to a fifth of today's coverage error) at E158's cost: 2.2x `jim_line`
on a plain line, more where a stroke has many short segments (a circle r 12, 1.5 px: 140 K, twice the disc it outlines). The
strips cost each shape a walk per strip it touches. The known steps toward 2x (svg.md: a reciprocal square root, a
one-cell fast path, DIVQ) are not taken.

**Not measured on the unit.** For the Platform lane: the gear and the screen from `test_gfx_path` drawn on the unit
in strips through the list, with the cells in cached SDRAM (write-through: each cell is read, added to and written).

## E166: Still pictures the core keeps for a module (2026-12-06, platform lane)

**Asked (the owner):** "do all 4!" (display.md's direction, item 4: kept pictures from the core).

**Built:** two optional calls in the module ABI (an ABI 7 amendment, `module.h`): `still(state)` says what the
still part of the screen shows as a number; `draw_still(state, canvas)` draws it. The core keeps one picture (the
screen's width by the rows above the bottom bar, from big memory the first time a module asks), redraws it only when
the module, its state, its number or the safe area changes, and puts it on the screen (`jim_image`, one list call)
before `draw()`. Without the memory, `draw_still` is called every frame into the screen itself.

**Gears moved onto it:** its own 85 KB art buffer, the art drawn in `idle()` and copied in `draw()` are gone; `still`
is its picture's key with the spin (and the frame, while sparks flicker). `test_engine_gears`' golden hash is
unchanged. One golden changed on purpose: `finder-applied.png`, after the safe area shrinks: Gears' art had covered
the bottom bar's rows (it always copied 136 rows); the core's picture stops above the bar, and the bar shows.

**On the unit it crashed (2026-12-06, found while trying E167's frames).** About one boot in two, 1-2 s in, a hardware
error (HWERRCAUSE 0x03, external memory addressing), always while Gears drew its still picture; each time at another
instruction. Bisected: main before this change ran clean; the change with the still picture switched off ran clean.
Probes ruled out the memory: the core reads and writes above 48 MB fine. **The cause: the stack.** The core drew the
still picture inside the present, so the gears' outlines (their local arrays) sat on top of the present's frames, and
the audio interrupt, which runs on the same 4 KB scratchpad stack, on top of that: past the scratchpad's bottom.
**Fixed:** the core draws the picture before the present, where it calls `idle()`; the frame only puts it on screen.
The picture is now the core's own memory (`JIM_OS_STILL_BYTES`, in `.slow`, not loaded), not big memory taken at draw
time. A stack high-water mark now prints every 10 s (`stack: least free bytes`): **596 of 4096** after the five pages
(gears with 8 notes, the drum sampler, the mixer, the tape rolling), no crash, 0 late; presents as E164's (tape 5.5 ms,
gears 4.7 ms, gaps 30/33/34 ms). 596 bytes is thin: anything drawn deeper (the path filler, E165) is to be measured
by this line on the unit.

**Also found:** the image carries the 0x02000000 segment's bss as file bytes (about 480 KB of zeros; a 160 KB static
there added 160 KB to the image). Not changed here.

## E167: The start screen: the logo animating in until the setup is back, then the mode left (2026-12-06, the owner)

**Why.** At a start the unit showed synth mode with the default sound, then about 2 s later (the store's mount, E153:
2.1 s) the setup kept across restarts arrived and the sound changed under the player. The owner chose a start screen
over always starting in tape: "startup screen is fine, a fun animation of JimOS logo animating in".

**What.** `core/os/src/splash.c` (drawing only) and os.c (when): from `jim_os_start` the JimOS logo animates in. The
face opens from its middle row (0-450 ms). J, i, m, O, S drop one by one in the encoders' colours with two bounces
(250-1140 ms). A sweep turns them white (1250-1650 ms). The screen stays at least 1.8 s, then until `jim_live_restored()`
and no sample is still settling (E147); past 1.8 s four dots take turns under the logo. Cap: 8 s, then the shell as
before with a warning (a store that never mounts). Keys, encoders and MIDI are ignored while it's up, so nothing plays
or changes. Frames at the shell's frame clock while it animates, then one each 150 ms as the dots move, so the mount's
steps between passes keep their time. Log: `os: start screen down at N ms: the setup is back`.

**The mode left.** The setup (live.c) gains a last record, `'W'` u8 mode (synth, drum, tape, mixer), put back by the
restore behind the start screen. Older JimOS stop reading at it, having read everything else. A mode change alone
isn't saved (that would be a store write at each mode key): it goes with the next save, and always with the power
switch's (`jim_live_save` compares the mode too).

**The logo.** `tools/gen_logo.py` now also emits `jim_ui_logo_part` (the bitmap's pixels inside a box) and
`jim_ui_logo_pieces` (the face's and each letter's box), so the animation moves pieces without hard-coded pixels.

**Simulator.** Off by default, so the other sessions keep their timing; the `splash` command raises it.
`tests/ui/splash.jss`: a setup saved in drum mode (`data/drum_mode.setup`, made by the simulator: `press drum`, then
`switch off`), the start screen at 300, 700 and 1400 ms (goldens splash-face, -drop, -sweep), drum and f3 pressed
meanwhile and silent, down at 1816 ms, then drum mode with the restored kit (splash-drum). A first version restarted
the shell for `splash`, and the restore in the same instant overflowed the audio's event queue ("refused: busy"): a
simulator artefact (the unit starts the shell once, and restores 2 s later); `splash` no longer restarts.

**For the unit (not yet run: the unit was held by another session):** from RAM, expect the animation, then
`live: setup restored` and `start screen down at` about 2.1-2.5 s, the mode last used, no sound change after it shows,
0 late. Watch the mount's time against E153's 2.1 s (the start screen draws while it mounts).

## E168: The path filler made fast enough for Gears (in progress, platform lane; the owner: "yes speed work")

**Why:** Gears ported to the path API (E165) draws its still picture in 8.48 M simulator cycles against 1.76 M with
today's lines (`bench_gears_screen`, every part showing): 4.8x, about 35-40 ms on the unit, while the gears turn every
frame. Each part costs 4-5x (rims 2.0 M, black tops 0.7 M, bottom edges 1.0 M, circles most of the rest); batching
Gears' small strokes into one path saved 2 %. The owner wants one drawing system, so the filler has to get fast.


**What the simulator charges** (measured with a loop of each, `bfin-elf-run`, as the PRM 4-21 says): an
instruction 1 cycle, a 32-bit multiply 3, a 16-bit multiply, DIVQ and SIGNBITS 1, a branch not taken 0 extra, taken
and predicted 4, mispredicted 8; no load-use or address stalls. `__builtin_clz` is a library call (about 50). An
estimate built from the instruction trace with these costs came within 3 % of the measured cycles, so it was the
profiler (per source line, from `--trace-insn` and `addr2line`).

**Steps** (`bench_gears_screen` with the port applied; simulator cycles a picture; Gears' own work, its geometry and
building the paths, is 0.44 M of each):

| Step | Cycles |
|---|---|
| the port on E165's filler | 8.32 M (8.48 M when E165 was logged) |
| div16 by DIVS + 16 DIVQ (PRM 15-19..15-24) on the Blackfin; the C steps for the host and divisors over 0x7FFF | 7.03 M |
| sweep: branch-free blend, the right-edge test out of the cell loop (zero coverage still skips the blend) | 6.66 M |
| the walk: one-cell pieces inline, 16-bit products, signs by mask, no per-piece pointer multiply | 6.32 M |
| touched groups as bytes, the row's span as ints, alpha by a 16-bit multiply, groups cleared as read | 6.12 M |
| unit(): the slope off the nearer axis and a polynomial for 1/sqrt(1+t^2) (within 1.3e-4), no square root | 5.71 M |
| a shape inside its band walks its edges with no clipping tests | 5.58 M |
| the C division steps out of line (they made the hot code long enough for far branches, 4 cycles each) | 5.43 M |
| one piece call a row; the slope's division only in the multi-column case | 5.39 M |
| inside means under 128 px too, so no length test an edge; two group marks and a loop that seldom runs | 5.19 M |
| a steep edge's true slope (quality, below); the miter join's and the band's divisions by DIVQ | 5.10 M |
| chain() out of line again (it had been inlined into join, 188 bytes of stack) | 5.14 M |

Tried and dropped: the C division without branches (masks: 8.73 M; conditional moves: 8.91 M, GCC branches anyway),
always blending (6.75 M against 6.66 M), the multi-column piece out of line (+40 K), skipping four empty groups at
once (+150 K), two-row edges special-cased (no change), `-O2` (5.40 M) and `-Os` (7.09 M).

`bench_path` (whole canvas, before -> after): 100-px stroke 44.0 K -> 31.2 K (jim_line 20.0 K), circle r 12 140 K ->
77 K, disc r 12 67 K -> 50 K, dot r 2 18.7 K -> 13.1 K, gear stroked 1.48 M -> 1.06 M, gear filled 760 K -> 584 K.

**Result: 5.14 M against 1.76 M, 2.9x; the target was 2x (3.5 M).** The Gears port is not committed. Where it goes
now (estimated, a picture): walking edges into cells about 2.4 M (3900 edges, 9800 row pieces, 4200 of them across
columns), the sweep 1.2 M (23 K cells read, 12 K blended, 22 K groups of 8 visited), the stroker 0.6 M (1600
segments). The C is near what GCC makes of it: the hot loops spill to the stack and branch round each other; a piece
costs 40-50 cycles where its arithmetic is about 20. What is left is two kernels in assembly, the sweep's cell loop
(about 0.3-0.4 M estimated) and the edge walk (about 1 M), which would bring it to about 3.5-3.8 M: to be measured on
the unit (AGENTS.md), as must DIVQ (the simulator only).

**Quality:** the slope of an edge was capped at one pixel a column, so a steep edge's piece across a column got too
little height in its first column and too much in the next (up to a third of a pixel's coverage moved one pixel
over); it is now the edge's own. Normals are rounded the same either way round. test_gfx_path's screen: 514 of 51200
pixels differ, at most 32/255 a channel, along steep lines and round edges; side by side at 3x and 8x, the same
picture. Strips equal whole and list equals direct still hold.

**Stack:** the deepest jim_stroke chain is draw 220 + stroke_to 40 + join 24 + chain 164 + walk_rows 68 bytes (+4 a
clipping split), against 232 + 24 + 24 + 160 + 56 a level before (`-fstack-usage`). L1 unchanged (bank B 316 bytes
free): no table was added.

**For the unit:** the cells (16 KB) are cached SDRAM written through; every cell write goes out. Drawn outside the
present (Gears' still picture in `idle()`), the filler could use the strip buffer in L1 instead: a
`jim_path_scratch(void *, size_t)` that points the band's cells there (and clears them) for the call's duration. The
simulator can't show it; measure it on the unit with the kernels.

**The unit's crashes were a silicon anomaly, not the stack (2026-12-07, platform lane).** Main at 2af9a27 crashed at
its first frame on every boot (hardware error 0x03, "an access was attempted to reserved or uninitialized memory",
PRM rev 2.2 HWERRCAUSE table), always the same registers: in the block checksum, a row pointer stepped past the
strip's last row to 0xFF908000, one past L1 data bank B, and the load after the loop's predicted-not-taken exit
branch read it speculatively. **Anomaly 05000245** (NR003768H p. 5, "False Hardware Error from an Access in the Shadow
of a Conditional Branch"): such a load raises the error though it is cancelled. GCC's `-mspecld-anomaly` emits the
same code on or off. Clearing `.sdram` at start (a diagnostic) didn't help; the anomaly explains every crash since
E166, the "stack overflow" of E166's write-up included (the still picture then ended exactly at 0x04000000).
**Fixed:** the strip's rows are the screen's width apart (640 bytes on the unit, not 800: the last step stays inside
the strip); the still picture keeps 2 KB after it (`JIM_OS_STILL_BYTES`); fast scratch lent to `idle()` and the path
filler is 2 KB short of the strip's end. **The rule:** no buffer ends flush against reserved memory (L1 banks' ends,
the scratchpad's bottom, SDRAM's top at 64 MB).

**Paths on the unit, Gears with 8 notes** (from RAM; the filler's cells lent the strip buffer in L1, `jim_path_scratch`;
a library-owned path buffer when `jim_path_begin` is given none): the still picture **6.1 ms with today's lines, 21 ms
with paths** (3.4x; mean over 300 pictures, logged as `still picture: mean us`); frames 30 a second either way, 0 late;
the stack's least free **552 bytes with lines, 204 with paths**. The port stays out until both come down.

**Assembly kernels: faster in the simulator, slower on the unit (2026-12-07).** The sweep's row and the edge walk in
Blackfin assembly (hardware loops, DIVQ inline, the anomaly-05000245 rules kept) took Gears' ported picture from
5.37 M to 4.64 M simulator cycles. On the unit, from RAM, Gears with 8 notes: **28.4 ms a picture against 21 ms
with the C filler**, frames 27 a second instead of 30; stack least free 588 bytes (fine). Likely: the kernels' arguments
and working state are static structs in SDRAM (write-through) where the C keeps them in registers; the simulator has
no memory model. Not merged (the branch is kept). The simulator's ranking can't be trusted for memory-bound code:
measure on the unit first. What's left for Gears: 21 ms with paths against 6.1 ms with today's lines.

**One drawing system (2026-12-07; the owner: "yes" to switching Gears, "I do like the nice smooth aliasing").** Gears
draws with paths; `jim_line`, `jim_polyline`, `jim_polygon` and core/gfx/src/shapes.c are deleted, with their test
(`test_gfx_shapes`: its colour-mix test is now `test_gfx_blend`), `bench_shapes`, and the svg prototype
(`bench/svg`, `bench_svg`; in git history). Lines, curves and shapes are `jim/path.h` only. Gears' goldens and its
screen hash (0x14706a79) changed on purpose: smoother edges, the same picture (looked at: start, square, octave).
The frame clock now counts a still picture drawn for the frame, and drawing may take half the main loop (it was a
quarter, E89): **on the unit, Gears with 8 notes at about 19 frames a second** (gaps 49-59 ms; the picture 23 ms,
the present 3.7 ms), back to 30 when it stops; the tape at 30; 0 late; stack least free 516 bytes; no crash.

**Released and installed (2026-12-07):** `SOUND27.OP1` (package sha256 adad47a5…, main at 319a4ed): one draw a
frame played into the strips (E164), still pictures kept by the core (E166), the anomaly-05000245 fix (E168), the
path API and its faster filler (E165, E168), Gears drawn with paths, the old lines deleted, the partial redraw and the
modules' strip checks gone. Checks: `check.sh --device --full` (85 Blackfin, 96 host with the UI sessions); the four
nets from RAM (hang, NMI, crash, stall: each restarted into the installed image by itself and was reported at the next
boot); the bursttest (`ppi 00080800`, 0 late); a dry run from RAM (mounted in 1.01 s, the setup restored, 0 late,
stack least free 556 bytes, no crash); the emulator gate (the panel 106 steps and the display's 27 values as TE-BOOT).
Installed the same day (the owner held COM; S5's copy, sha256 compared): it booted from the NAND, storage mounted in
1.01 s, the setup restored, 0 late, stack least free 568 bytes.

## E169: Two frames on the panel, swapped at its refresh (2026-12-07, platform lane; the owner: "let's do the two frame swap")

**Why:** the changed blocks were copied into the frame the panel was streaming, strip by strip over the 3-6 ms a
present takes, so a moving screen could show new rows above old ones (display.md, "A frame is never shown whole").
The stock application keeps two frames (E23). Stage 3 of display.md, its first half; the frame clock is the second.

**Manual first.** The video is a large descriptor list looping to itself (CONFIG 0x74B5, NDSIZE 4): at each frame's
end the DMA fetches the next descriptor's address, then the start address, from the descriptor in RAM (ADSP-BF52x
HRM rev 1.2, pp. 6-15 to 6-17, Table 6-1); CURR_ADDR (p. 6-79) and CURR_Y_COUNT (p. 6-84) are read-only. So a swap
is a RAM write of the descriptor's start address, made mid-frame (more than 8 lines left) with interrupts off so a
fetch never reads half of it: **no register is written** (S4).

**What changed** (`platform/op1` only): a second frame in `.persist.6frame` (after everything older images put in
`.persist`, so a RAM run to or from an older image is unaffected), a copy of the first at start (the unshown ends of
lines are never drawn). A present draws its list as before; before its first copy it waits until the video streams
the frame queued last (it takes it at its next refresh), then copies the changed blocks into the other one, each frame
with its own checksums (`sums[2]`, `copied[2]`, in cached SDRAM: L1 bank A has 2 KB left), and queues it. The wait
isn't counted as drawing's cost. The screen request (`jimos screenshot`) reads the frame queued. Before a hand-over to
an image run from RAM, the first frame is streamed again (`jim_hal_op1_display_home`, from `ramrun.c`). The frames log
line gains "swap wait us" (mean) and "late" (swaps the video hadn't taken after 25 ms). The paused stash of
2026-12-06 (with E167's number) was its draft; the crash it was paused for was anomaly 05000245 (E168), fixed since.

**On the unit, from RAM** (main at d924ba1 plus this): two frames on; swap wait mean 1 us, late 0 throughout. Gears
with a chord held: gaps 49/60 ms (as E168's 49-59), present mean 3.8 ms; the tape playing: 30 frames a second, gaps
31/33/34 ms, present mean 5.0 ms (as before); a still page under 1 ms of the loop. 0 late audio, stack least free 536
bytes, no crash. Run from RAM again over itself: the hand-over put the video back on the first frame and the new
image started on it, the picture right. The screenshots read memory, not the glass: whether the tape now looks
smoother is the owner's eye.

## E170: Gears' screen toward 60 a second, by one drawing system (2026-12-07, platform lane; the owner: "do one, two, three all at the same time", "the fill drawing api is not going to be used that much")

**Why:** Gears with notes held ran at 15-17 frames a second on the unit (E169's log: gaps 49/60 ms; its picture 23
ms, drawn into a kept picture in SDRAM, then the present 3.8 ms). The owner wants every animation smooth through one
system, the screen the priority after audio, and Gears at 60. A 60 a second frame is 16.7 ms, and audio's interrupt
takes about a third of the processor with a chord held (`cpu 319 permille`).

**What changed:**
1. **Drawing gets the main loop.** `FRAME_SHARE` 2 -> 1: the next frame is due once the last one's drawing time has
   passed, not twice it. `FRAME_MS` stays 33 (30 a second at most) until the frame clock is settled with the owner:
   the simulator's sessions catch animations at other moments at 16 ms (23 sessions, timing only).
2. **Thin strokes drawn directly** (`core/gfx/src/path.c`, the "liner"): a stroke up to 2.5 px wide is no longer
   outlined and filled. Each segment is a run of columns (rows if steeper than 45 degrees); in each the stroke is a
   slab about the line, as thick as the stroke is across that way (hw x sqrt(1 + slope^2), from the unit normal
   E168 already finds without a square root), its area shared exactly over the pixels it lies on, a byte of coverage a
   pixel, clamped at one and blended once. Segments sharing a column split it by their share of it, so a curve's
   joints don't show; at a sharp vertex both run on past it by the miter's length (hw x tan(turn / 2), at most a
   square corner's) and the overlap clamps. A frame's list keeps the runs (8 words each, `L_RUNS`), worked out once,
   not the path: playing them into a strip is only the slabs. Approximate where an edge crosses a row inside a column
   (at most slope / 8 of a pixel moved over) and at sharp corners past 90 degrees (the miter's tip is cut square);
   strips equal whole and list equals direct still hold exactly (test_gfx_path). Side by side at 3x and 8x with
   E168's: the same picture, a touch lighter at the joints (test_gfx_path's screen, Gears' goldens; looked at).
3. **Fast memory.** Thin strokes' coverage is lent the strip buffer's rows unused at the unit's width (2.7 KB of L1
   bank B2, 512 bytes clear of the bank's end) during the present (`jim_path_stroke_scratch`); the stroker's working
   state (`sink`, the coverage's band, the join's points) is in L1 bank A (`.l1a_bss`, 404 bytes): SDRAM is
   write-through (E156), so every store there goes out. `path.c` and `list.c`'s code runs from L1 (+9.3 KB; L1 code
   11.6 KB free).
4. **Kept pictures deleted** (ABI: `still`, `draw_still`; `JIM_OS_STILL_BYTES`, 162 KB of SDRAM back to the slow
   arena). Gears draws its art in `draw()`, once a frame, into the list and the strips in L1. Its arrays moved off the
   stack (`ring`, `points`, `train`, `order`: 784 bytes; the core's help hints, 480), since a module's draw() runs in
   the present, on the 4 KB stack the audio interrupt shares; modules' statics go to SDRAM with their code (op1.ld).
   The first try overflowed the stack (a misaligned access in the audio path, SP 0xFFAFFF88, below the scratchpad):
   E166's cause again.

**Simulator** (`bench_gears_screen`, now a whole frame as the unit draws it: draw() into a list, played into 8
strips): Gears' still picture 5.37 M -> 3.95 M cycles with thin strokes; the whole frame 4.99 M, of it the list
1.75 M (16.7 K words). `bench_path`: a stroked gear 1.06 M -> 0.56 M whole, 1.42 M -> 0.45 M in strips; a circle
77 K -> 61 K; a 100-px line 31 K -> 40 K (slower: one long run); fills unchanged.

**On the unit, from RAM, Gears with four notes held** (present = list written + played + blocks copied; wall time,
audio's interrupts included):

| Step | Present, ms | List, ms | Frames a second |
|---|---|---|---|
| before (E169: kept picture 23 ms + present 3.8 ms) | 26.8 | - | 15-17 (gaps 49/60 ms) |
| thin strokes, drawn in draw(), all of core/gfx's code in L1 | 29.6 | 11.9 | 27-28 (gaps 34/36 ms) |
| the stroker's state in L1 bank A | 26.2 | 9.1 | 28-30 (gaps 31/35/41 ms) |
| only path.c and list.c in L1 (kept) | 26.4 | 9.3 | 28-30 (gaps 32/35/39 ms) |

Tried and measured: Gears' screen code in L1 too (no change, 11.8 against 11.9 ms: the instruction cache serves
it); all of core/gfx's code in SDRAM (27.2 ms: L1 saves 1.2 ms); Gears' fills skipped (a diagnostic: 22.6 ms, so its
filled shapes cost about 4 ms). The tape: 4.8 ms a present (5.0 before). 0 late throughout; stack least free 528
bytes; no crash in 3 minutes of runs.

**Where Gears' 26 ms goes now:** the list (Gears' geometry, the paths built, the runs worked out) 9.3 ms; thin
strokes played about 10.6 ms; fills about 4 ms; the blocks' checksums and copies about 2.4 ms. 60 a second needs
about 15 ms with audio as loud as this. Not reached: the next candidates are the fill filler's state and cells in L1
(it still uses SDRAM), fewer runs a frame (Gears' rings and arcs at fewer segments), and the data cache's write
policy for drawing's page (write-back would keep these stores on chip; a new cache setting, SAFETY.md S4 evidence
first).

## E171: The core's SDRAM page write-back (2026-12-07, platform lane; the owner: "changing to the data cache, I absolutely approve")

**Why:** E170 found drawing's stores to SDRAM costly (the stroker's state moved to L1: the list 11.9 -> 9.1 ms); the
data cache is write-through (E156), so every store to the core's SDRAM goes out. The owner: the screen at 60 nearly as
important as audio.

**The manual (Blackfin PRM rev 2.2):** p6-40, three cache modes, chosen per page by its data CPLB; write-back
allocates on reads and writes and writes a line to memory only when it is replaced. p6-62 (DCPLB_DATA): CPLB_WT 0 is
write-back; CPLB_DIRTY must be set or a store to a clean page is a protection exception. pp. 17-5, 17-7: FLUSH writes
a dirty line back, FLUSHINV also invalidates it. The BF52x anomaly list has nothing on write-back. The stock
application's table is loaded at run time (E156), so its choice isn't known: the owner approved this one.

**What changed** (`cache.c`, `crash_entry.S`, `bulk.c`, `nand_write.c`, `op1.ld`): the 4 MB page at 0x02000000
(.sdram_bss, .sdram, .sdram_rodata: the core's, the UI kit's and core/gfx's state, the display list, the block
checksums, 0.5 MB used, op1.ld asserts it fits) is write-back, locked in data CPLB entry 1; the miss handler now
replaces entries 2-15. No DMA reads that page (the panel reads .persist, uncached; memory DMA's copies read the strip
in L1). DMA that writes it is preceded by `jim_op1_dcache_before_dma` (FLUSHINV over the range's part in the page):
the NAND's page reads, memory DMA's clears. The whole-cache invalidate (DMC off and on, for ranges over 16 KB) and
turning the cache off (every restart and hand-over) first FLUSH the page's used part.

**On the unit, from RAM:** `dcache: on, DMA coherence ok` (the start-up self-test's buffer is in this page: written,
cleared by memory DMA, read back: the flush before DMA works); storage mounted in 0.99 s with the setup restored (the
NAND's DMA reads into the page); handed over to and from images run from RAM. Gears with four notes: present
26.6 ms (26.4 before), the list 8.6 ms (9.3); frames every 31-42 ms (mean 35); 0 late; stack least free 528 bytes.
**A small gain: drawing's time is now mostly its own computation** (the simulator, which has no memory costs, puts
this frame at 4.99 M cycles, 12.5 ms), with audio's interrupts taking about a third of the processor beside it.
Kept: correct, verified, and the stores the screen makes no longer compete with the video and audio on SDRAM. The four
nets (restart paths) to be run before the next release.

## E172: The drawing engine's fixes from a profile (2026-12-07, platform lane; the owner: "let's fix the engine!")

**The profile** (`bench_gears_screen` under `bfin-elf-run --trace-insn`, instructions by function, a frame's share
of drawing; audio's process() in the bench excluded): the thin-stroke drawer 40 % (`run_draw` 24 %, `thin_sweep`
16 %), working the runs out of paths about 18 % (`run_make`, `liner_to`, `unit`, `walk`, `jim_line_to`), Gears'
black tops (path fill) about 8 %, the strips' clears and Gears' 1-px tooth walls (`jim_fill`, about 1,000 calls a
frame) about 5 %. Division: almost all of the library's calls (`__divsi3`, 2,568 in four frames) are audio's
(`jim_svf_design`); Gears' picture makes about 200 a frame, under 1 % of drawing: not changed.

**Changed** (pixels identical: test_gfx_path, Gears' screen hash, every session's golden): a run carries the rows it
touches (10 words, was 8), so a band skips it with two comparisons; the thin strokes' band marks the groups of 16 cells
touched in each row (a bit each, `marks`), and the sweep visits only those, eight empty groups at a look; `jim_fill`
stores two pixels at a time. A bug on the way: a fill clipped to nothing (x1 < x0, a tile beside it) wrote one pixel
(test_os_tiles caught it).

**Results:** simulator, a Gears frame 4.99 M -> 4.84 M cycles (-3 %; the list 1.79 M, 19.2 K words). On the unit,
Gears with four notes: present 26.4 ms (26.6 before), list 8.8 ms; with one note (audio 20 % instead of 32 %): present
22.5 ms, list 7.4 ms, 30 frames a second. **Not the gain hoped for:** Gears' strokes already skipped most strips at
the stroke level, and the empty space the sweep skips was little. Drawing Gears is about 18 ms of processor time on
the unit either way (wall time less audio's share), about 1.5x the simulator's 12 ms. 60 a second needs it at 11-13 ms.

## E173: Where a Gears frame's time goes on the unit (2026-12-07, platform lane; the owner: "yes")

**Measured** (the frames log line now splits a present: the list written, played into the strips, the blocks'
checksums and copies; wall time, audio's interrupts included; Gears with four notes, audio 32 %): list 8.8 ms, play
15.5 ms, checksums 0.84 ms, copies 1.13 ms. A diagnostic walk of the list with nothing drawn (every call's header
read, as each strip does): 0.13 ms, so reading the 36 KB list eight times a frame costs about 1 ms, not the play's 15.5
(the suspicion of E172 dropped).

**Fills' cells lent L1 too:** the path filler's 16 KB of cells were in SDRAM; a fill and a thin stroke never run at
once and each leaves its cells zero, so both are lent the same 2.7 KB of the strip buffer during the present (path.h
says so; `jim_path_scratch` no longer clears its own 16 KB at each call back). Play 15.5 -> 14.9 ms, present 26.5 ->
25.7 ms; pixels identical; stack least free 508 bytes.

**What it says:** the unit runs both the list (8.8 ms wall, about 6.0 ms of processor time) and the play (14.9, about
10.1) about 1.33x the simulator's figures (4.5 and 7.6 ms), evenly, with drawing's data now on chip or in the
write-back cache. No one stage is a memory trap left; Gears' frame is about 16 ms of processor time, and 60 a second
with four notes leaves about 11. What's left is fewer instructions.

## E174: Thin strokes blended straight onto the pixels; runs from each segment's direction (2026-12-07, platform lane; the owner: "1 and 2 ... do the work and I'll let you know if it looks bad")

**Changed** (`core/gfx/src/path.c`, `list.c`): a thin stroke's pieces are blended onto the canvas as they are worked
out, with no coverage buffer and no second pass (`thin_sweep`, the group marks of E172 and `jim_path_stroke_scratch`
are gone; the fills' cells keep E173's L1 loan). A segment's slope and slab thickness come from its direction
(`direction()`: the slope off the nearer axis that `unit()` already divides for, and sqrt(1 + t^2) as a polynomial,
within 1.2e-4), not two divisions a run; a run is written in place in the list. Strips equal whole and list equals
direct still hold (test_gfx_path).

**The trade:** where two segments share a pixel (a curve's joints), it gets a + b - ab of the colour rather than
a + b. A stroked circle of radius 12 carries 94 % of its area's light (it was within 2 %); test_gfx_path's bound is
now 92-102 %. Side by side at 3x, 4x and 8x (test_gfx_path's gear and envelope, Gears playing): no difference seen.
The owner judges it on the unit.

**Results:** simulator, Gears' frame 4.84 M -> 4.10 M cycles (-15 %; the list 1.79 M -> 1.69 M). On the unit, four
notes: play 14.9 -> 13.2 ms, the list 8.8 -> 8.9 ms (writing in place gained nothing there), present 25.7 -> 24.0 ms,
frames every 29-42 ms; 0 late; stack least free 524 bytes. Since E169's 26.8 ms (kept picture plus present) and 15-17
frames a second, Gears is at 24 ms and a steady 28-30; 60 needs about 16 ms with this audio load.

## E175: Gears simplified for 60 a second (2026-12-07, platform lane; the owner: "the 'grind' doesn't need to be as dramatic and we don't need as much detail", then "the simplified look kinda looks better")

**Changed** (`modules/gears/screen.c`): three spokes (six), the hub and axle circles in 16 and 8 segments (28, 12),
no edge up the wall where a tooth turns (the walls plain grey, their bottom edge kept), the grind's ring thin and
quieter (1 px at 0.8x, was 1.6 px at 1.4x) and at most 3 shorter sparks (7), the resonance's rings 2 in 28 segments
(3 in 40), the sub's ring 32 segments (48). Tried and dropped: 4 points a tooth (6): the teeth turned to zigzags.

**Measured:** simulator, Gears' frame 4.10 M -> 3.16 M cycles (-23 %; the list 1.69 M -> 1.18 M, 14.4 K words). On the
unit, from RAM: one note 14.9 ms a present (audio 20 %), four notes 17.6 ms (audio 32 %; was 24.0). A 60-a-second frame
is 16.7 ms: one note fits, a four-note chord is just over. The frame clock still caps at 30 (FRAME_MS 33) until it
locks to the refresh. 0 late; stack least free 500 bytes. Goldens updated, looked at (gears-open, gears-sine,
gears-playing beside today's).

## E176: Gears' encoders as the mockup, thicker lines, tinted walls (2026-12-07, platform lane; the owner)

**The owner:** thicker lines across the board, a little simpler, the depth the mockup shows easier to see on the
OP-1's screen; and the encoders: blue shape, green cutoff, white detune, orange grind; shift blue sub, green
resonance, white env, orange grind after (fewer turns to toggle).

**Changed:** `gears.c`'s parameters in that order (`PARAM_*`; `.params`), grind after a choice (`before`, `after`:
one detent flips it, module.h `choices`), a `gears.grind` note for sessions. The screen's parts follow the encoders'
colours as the mockup has them: the driver blue (shape), the sub's ring blue, the train and the resonance's rings
green, the detune's ghost white, the grind's ring and sparks orange. Line widths about 1.4x (0.8-1.4 px -> 1.1-1.9
px). The walls are the gear's own colour at 0.375 (were a dark grey, hard to see on the panel), and their bottom edge
line is gone.

**Goldens, on purpose:** Gears' sound tests that set parameters by meaning (play modes, grind, grind level) were
remapped and kept their hashes exactly: the reorder is right. The shared chords scenario sets parameters 1 and 2 by
number, which on Gears are now the cutoff and the detune (were the resonance and the shape): Gears' chords hash and
the four tests that play it through an effect (drive, EQ, delay, reverb) changed. Rendered and compared with
`audio_stats.py`: identical to 1.5 s, then brighter (the cutoff opens), no clipping, DC under -68 dB. Sessions that
read Gears' encoders by position (controls, shell, sounds, presets_save, sound_mods, m5_pages) follow the new layout;
the screens changed (looked at: shell-start, shell-synth-help, gears-sine, gears-playing). A saved Gears sound loads
its values onto the new controls (no compatibility, the owner).

**Measured:** simulator, Gears' frame 3.16 M -> 2.90 M cycles (the list 1.18 M -> 0.98 M, 12.1 K words); on the
unit, from RAM: four notes 15.0 ms a present (17.6 before), one note 13.2 ms: both under a 60-a-second frame (16.7
ms). 0 late; stack least free 484 bytes. The frame clock still caps at 30.

## E177: Gears' teeth fixed to the gear; nothing dims (2026-12-07, platform lane; the owner: "the teeth on the gears keep flashing in and out", "don't lower the opacity of the other parts")

**The flashing:** each gear's outline was sampled at fixed angles on the screen (6 a tooth) while the teeth's wave
slid through them as the gear turned. A square tooth's edges, and a pulse narrower than a sixth of a tooth (the pulse
span narrows to a tenth), fell between samples in some frames and on them in others: teeth came and went. Now the
points are fixed to the gear and turn with it (`outline()`), each tooth sampled at the same phases every frame; for
the square and pulse span the points sit at the edges (either side, 1/64 of a tooth), so a narrow tooth always shows,
with square sides. Four consecutive frames of a narrow pulse turning (the simulator): every tooth in each.

**No dimming:** turning an encoder changes its parameter and its part responds; the other parts keep their brightness
(`dim_for` and DIM gone). A turned shape's name still shows top left for 0.8 s.

Goldens and Gears' screen hash changed on purpose (looked at: gears-sine, gears-square).

## E178: Gears' screen follows the sound (2026-12-07, platform lane; the owner)

**The owner:** the rightmost gear fades 0 to 100 % as the cutoff rises, then the next begins (and back); no wave
name on the screen; the grind's sparks only while it plays (its ring stays); detune only the white gear on top of the
driver; the envelope's amount zig-zags the train; the gears turn with the synth's sound, faster for higher and louder,
never with the keys themselves.

**Changed:** `place()` takes the cutoff as 1 to 6 followers in Q15: the last one shown has the fraction as its
opacity (walls, black top, rim, hub, spokes, axle, its resonance rings, its sparks); `gears.gears` still counts a
gear once it is half shown, so sessions read as before. The alternating pull off the line is the envelope's amount
(was the detune); the detune is only the white gear, fading in over its first quarter. `process()` turns the driver
from its own output: the block's mean level and its zero crossings (about twice the pitch, more for brighter sound),
each smoothed over about eight blocks; about 0.4 turns a second at a level of 0.3 and 262 Hz, at most 1.3. A key
held while the envelope is silent turns nothing. The sparks need that level above 160 (about -46 dB). The shape's name
is gone from the screen (grind after's stays).

Audio unchanged (every Gears and effect golden as E176); the screen hash and the Gears pages' goldens changed on
purpose (looked at: the fade in four steps, the zig-zag and the white gear, gears-playing).

## E179: The frame clock locked to the panel's refresh; the panel refreshes at 42.3 Hz (2026-12-07, platform lane; the owner: "let's get back to frame locking")

**Built** (`hal.h` `jim_hal_refreshes`, `hal_op1.c`, `panel.c`, `os.c`): the unit measures the panel's refresh at
start from the video's lines left (DMA0_CURR_Y_COUNT, read only, HRM rev 1.2 p. 6-84: two frame starts, cycle
counted) and counts refreshes from where the video is in its frame. The core draws a frame every `every` refreshes:
up a step as soon as a frame's whole wall time (the module's idle(), drawing, the keys read between strips, the wait
for the panel to take the last frame, and 1 ms for the start's lag) didn't fit, down a step only after a second of
frames that would fit one refresh fewer with a tenth to spare. A frame's refreshes count from its start. The
simulator has no refresh (`jim_hal_refreshes` period 0): it keeps the 33 ms clock, so its goldens stand. The "long
pass" log line now starts at 40 ms (was 20: drawing fills the loop now, and those lines buried the log).

**The panel refreshes at 42.3 Hz, not 60:** `display: refresh us 23672` at start, as E23's register snapshot of the
stock application said (timer 1's frame sync every 90,180 PPI clocks at 80 MHz / 21: 23.67 ms, "about 42 Hz
frames"); display.md's 60 Hz was assumed, never measured. The rates are 42, 21, 14. Changing the panel's timing is a
new write to it (SAFETY.md S8): not done.

**First try, wrong:** the lock used the present's own cost (15.6 ms for Gears with two notes) and chose every
refresh, while the main loop's whole frame took 21-24 ms: frames fell one and two refreshes apart, 42 a second on
average but ragged, the judder the lock is for. Fixed by the frame's whole wall time (above).

**On the unit, from RAM, Gears with two notes:** `frames a second: 42, drawing took us 19478` (after a first frame of
24 ms set 21 for a second); gaps 22/23/25 ms, present 15.9 ms, swap wait 8 us, 0 late, stack least free 512 bytes.
Every frame shown for exactly one refresh: the panel's full rate, steady.

**The help pages' stack (2026-12-07):** an image the owner used for 75 minutes logged `stack: least free bytes 152`;
help reproduced it (128). Help is drawn in the present, on the 4 KB stack the audio interrupt shares, and
`jim_ui_hints` kept two 64-entry tables (512 bytes) there: now static (main loop only). On the unit: help on the synth
(with and without shift), the tape, the mixer and the drum: 692 bytes least free; every mode's four T-key pages with
help on each: 640. **Four notes on Gears:** a frame's whole time is about 24.4 ms against a 23.67 ms refresh, so it
locks at 21 a second (two notes: 42).

**Gears three times faster (2026-12-07; the owner: "about 3 times faster"):** the driver's rate from the heard
output is tripled (about 1.3 turns a second at a level of 0.3 and 262 Hz), capped at 1.5 turns a second: meshed gears
pass teeth at the same rate, and above about 21 teeth a second (half a tooth a frame at the panel's 42) the eye loses
them and they seem to stutter or run back. Audio unchanged; the playing goldens and Gears' screen hash changed (the
gears caught at another angle).

**Speed on a log scale (2026-12-07; the owner: "faster at medium levels of both"):** the heard level maps in decibels,
-54 dB still to -24 dB full (Gears' output: a four-note chord about -27 dB, a note about -33), and the pitch by
octaves, 55 Hz (0.6 of the speed) to 1760 Hz (all of it); log2 in Q8 by a loop once a block. A note turns the driver
about 0.8 turns a second, a chord about 1.0, loud high playing reaches the 1.5 cap. Silence measures zero (no voice,
no output): the gears never creep. Screens with Gears caught turning changed angle (goldens, Gears' screen hash).

**Exponential, not logarithmic (2026-12-07; the owner: the log curve was "REALLY fast at low volumes and pitches"):**
the log mapping put a single note at 70 % of the level's range and any pitch at 60 % or more of the speed. Now the
speed grows exponentially along both scales: (2^(3x) - 1) / 7 along the level (-54 to -24 dB), 0.35 + 0.65 (2^(2x) - 1)
/ 3 along the pitch (55 to 1760 Hz); 2^x in Q8 by a quadratic. Turns a second: -40 dB 0.17, a note (-33 dB, 262 Hz)
0.35, a chord (-27 dB) 0.59, a high chord (880 Hz) 0.86, loud and high 1.43; the cap stays 1.5.

**The wild speeds on the unit (2026-12-07; the owner: "weird, wacky, and wild"):** a probe (Gears in the host build,
printing its level, pitch and speed every 10-100 ms) found three faults. (1) **A bug:** `log2_q8` returns unsigned,
so a level or pitch below its scale's floor wrapped to a huge value and was clamped to the top: quiet sound and low
notes turned the gears at full speed (also behind "REALLY fast at low volumes", blamed then on the log curve). Signed
now. (2) The level was smoothed over 6 ms, and two detuned oscillators beat: it swung 10 dB several times a second
and the gears lurched with it (0.23 to 0.62 turns a second on one held note). Smoothed over 0.2 s now (8 more bits
kept, so small steps aren't lost). (3) The output's zero crossings read a C3 as 98 to 315 Hz: the pitch is now the
sounding voices' frequencies, each weighted by its level now (a key held over a silent envelope weighs nothing).
After: a note starts still and eases up over about 0.2 s; held, C3 about 0.2-0.3 turns a second, C5 about 0.35-0.4,
steady; after it, the gears ease to a stop.

## E180: Every page under the frame lock; Gears' heaviest picture back to 42 (2026-12-07, platform lane; the owner: "do all four bullet points")

**The pages on the unit** (from RAM; `display: frames` lines, 10 s each, the drawing figures in microseconds):

| Page | Frames a second | Present mean | Notes |
|---|---|---|---|
| The synth page, silent; the drum page | none while still | (5.2 ms when it changes) | redrawn only when something changes |
| The tape rolling | 42 (gap 22/23/26 ms) | 5.9 ms | |
| The mixer, the tape rolling | 42 while its meters move | 5.8 ms | none when still |
| Help over Gears | 42 | 3.7 ms | its animated icon |
| Gears, every part showing (six gears, detune, grind, sub, resonance), a note | 21, now **42** | 18.0, now 14.7 ms | frame wall mean 17.9 ms, max 21.7 |
| The same, a four-note chord | 21 | 21.2, now 17.4 ms | frame wall mean 20.7 ms, max 24.7 |

The sampler wasn't measured (it needs a sample loaded on the unit). Only Gears' heaviest picture was under 42.

**Where Gears' frame went** (`bench_gears_screen`, every part showing, simulator cycles 3.04 M; each part left out in
turn): the rims 830 k, the black tops 760 k, the walls 430 k, hub and axle 230 k, spokes 90 k; detune, grind, sub,
resonance and the envelope 3-7 % each; six gears against four 18 %. Three changes, the picture the same:

1. **A solid fill** (`jim_fill_path_solid`, jim/path.h): the pixels whose centres are inside, nonzero, opaque, no edge
   shading, written as one plain fill a row's span. Each edge drops its crossings at the rows' centres into the row
   (a reciprocal table, not a division, for edges under 16 px tall); each row's few crossings are sorted and wound. A
   row with more than 24 crossings, or a shape over 200 rows, falls back to the exact-area filler. Gears' opaque tops
   use it: the rim, 1.9 px wide, covers the edge the filler shaded. 760 k to about 300 k. The goldens: 30-54 pixels a
   Gears screen, all on rim edges, one or two RGB565 steps (the brightest, a rim pixel 7 % lighter where the top's
   shaded edge no longer shows through). `test_gfx_path`'s `test_solid`: 16 random stars, every pixel of the box against an
   exact winding reference (bar centres within 2/16 px of an edge), written as a list and played in strips the same,
   a pixel-aligned rectangle exactly, a 30-tooth comb drawn by the fallback; a broken rounding fails it.
2. **Walls' equal columns in one rectangle:** a wall wrote a 1-px fill a column; columns covering the same rows are
   now one fill. 134 k less, 1,500 fewer list words.
3. Together: 3.04 M to 2.55 M cycles (-16 %); on the unit the chord's present 21.2 to 17.4 ms.

**What's left is the keys, not the drawing.** Two new log figures: `keys` in the display line (the encoder reads
between strips, E91) and `os: frame wall us mean/max` every 10 s (what the lock goes by, E179). The encoder reads cost
**2.4 ms a frame**: a read of the encoder expander waits about 0.47 ms on the I2C bus, every 4 ms of the present. With
the chord, the frame's wall time is 20.7 ms mean, 24.7 max: the lock needs a second under 21.3 ms to step up, and one
frame over 23.7 steps it down. The fix is to stop waiting: the encoder read started at one strip and collected at a
later one, or interrupt-driven I2C (M3.7). The main loop's own key scan (2.2 ms) and sensors (2.6 ms) wait the same
way between frames.

**No frame counting in Gears** (docs/drawing.md, speed 7): the turned part's name stayed 24 drawn frames (0.8 s at
30 a second, 0.57 s at 42, 1.7 s at 14). Now 0.8 s of audio frames, counted down in `process()`, and a last frame
drawn when the name goes. Audio unchanged; `gears-playing.png` (sparks seeded by the frame number: one frame more) and
the screen test's setup (a second of audio, not 30 idles) changed.

**The strips' last traces:** the module row tests were deleted on 2026-12-06 (2af9a27); Gears' remaining row tests
clip against the whole screen and stay. Two comments that still said the core draws a strip at a time are corrected.

## E181: The encoder read off the bus's clock (M3.7); the sampler page measured; the tape at rest (2026-12-07, platform lane; the owner: "start entirely with M3.7")

**The manual first** (ADSP-BF52x HRM rev 1.2): the TWI's master transmit and receive steps (p23-13 to 23-15), its
master programming model with MCOMP and MERR as the interrupt's sources (Figure 23-13, p23-24), TWI_INT_MASK at
0xFFC01424 (p23-42, p A-19), and the TWI as peripheral interrupt 20 (Table 5-3, p5-19: SIC_IMASK0 bit 20, SIC_IAR2
bits 19-16), IVG10 by default: above the audio's IVG11.

**The change** (`platform/op1/twi.c`, still the only file that touches the controller, SAFETY.md S4):
`jim_op1_twi_read_start` sets up the register-address transfer exactly as the blocking read does, with MCOMP and MERR
unmasked, and returns. The TWI's interrupt, routed to **IVG13, below the audio**, starts the receive when the address
phase completes (the same set-up as the blocking read's second transfer) and keeps the bytes when it completes; MERR
ends it as the blocking driver does (`stop()`). `jim_op1_twi_read_result` takes the result once, or gives up after the
blocking read's two phase timeouts. Every blocking call first lets a running split read finish: one transfer at a time,
as before. On the bus nothing changes: the same devices, registers, order and clock (the gate's panel traces equal
TE-BOOT's as before). The battery gauge's repeated start stays blocking. `keys.c` starts the encoder expander's read when
one is due (between strips, and at the end of the main loop's key poll so the blocking key scans don't wait for it) and
takes it at the next call; the quadrature decoder gets the pins as at the read's start.

**Stack:** the interrupt saves about 200 bytes and does not re-enable nesting, so audio waits for its few microseconds
rather than stacking on it; the worst case stays the audio render's. `stack: least free bytes 480`, as seen before.

**On the unit** (from RAM; Gears with every part showing, E180's procedure):

| | Before (E180) | Now |
|---|---|---|
| Key reads between strips | 2.4 ms a frame | 0.08-0.1 ms a frame |
| Four-note chord: frames a second | 21 | **42** |
| Four-note chord: frame wall mean / max | 20.7 / 24.7 ms | 18.5 / 19.6 ms |
| One note: frame wall mean / max | 17.9 / 21.7 ms | 16.1 / 17.0 ms |

Audio late 0 throughout (41 % of the audio CPU with the chord); no read failed. The main loop's own key scan (2.0-2.2
ms worst) and sensors (2.6-2.8 ms idle; 4-5 ms while the chord's audio takes 41 % and stretches its waits) still block:
they run between frames, and nothing measured needs them moved yet. The next step, if one does: the key expanders'
reads split the same way.

**The sampler page** (not measured in E180: it needs a sample; `sample 03.wav` from the unit's `samples/`, through the
library): drawn only when something changes; when it does, 2.8-3.1 ms a frame, at 42 (gap 22/23/24 ms) while its start
moves, 33-72 frames over the 10 s after a note (the playhead) and then none. `sample 01` and `02` on the unit are
digital silence: their flat line is right.

**The tape at rest** (the owner: why does it use CPU idling): stopped, it still read and interpolated all eight tracks a
frame, then multiplied them by the head's gain, 0 at rest. `run_tape` now skips that when the tape is still (not
rolling, no wind, scrub, coast or trick, and the head's sound faded out): the live sound passes, the tracks are zero,
the meter runs, and with a bounce the other tracks at the head are one sum for the block. Bit for bit the same (the
tape's goldens unchanged; `test_still`: silent, the input through, the bounce meter at rest; it fails with the bounce
sum left out). `bench_tape`, simulator cycles a frame: stopped 1008 to 94, the count-in (the tape still) 936 to 104,
playing and recording unchanged (972-1009, 1302-1342). On the unit `tape/tape` at rest 117 to 30 per mille, playing 118;
all modules at rest 247 to 158.

## E182: The unit negotiates USB high speed (the USB plan's step 0) (2026-12-07, platform lane; the owner: "plan one and five and then implement")

**The manual:** USB_POWER's HS_ENABLE (bit 5, 1 at reset) makes the controller negotiate high speed at the bus reset;
HS_MODE (bit 4, read-only) says it did, valid once the reset interrupt has come (HRM p26-97 to 26-99). TE-BOOT writes
0x20 then 0x60 (E30). JimOS had written 0 (full speed only) since E30, so no host would ask for a device qualifier.

**The run:** `jimos-os-hs` (built beside `jimos-os-miditest`, back to the installed image after 4 minutes whatever
happens): `jim_op1_usb_high_speed(1)` keeps HS_ENABLE in every USB_POWER write, the device qualifier is answered (USB
2.0, 64-byte endpoint 0, one configuration), and at high speed only the vendor interface is offered (MIDI's and disk
mode's 64-byte bulk endpoints aren't legal there). Processor only; nothing written to a chip.

**Result:** `usb: speed: high (HS_MODE 1)` a second after start; the Mac's IOKit `Device Speed = 2` (high). Every
developer command worked over it: the log, `jimos do`, `jimos crash`, the screenshot (0.3 s, 0.6 s at full speed:
endpoint 0's 64-byte packets are still the limit), and `jimos run` of the next image (905,856 bytes in 3.1 s, 5.3-7.5
s at full speed). That image, jimos-os at full speed, came back as before (`Device Speed = 1`, MIDI configured).

**So** the high-speed endpoint map holds (usb-high-speed.md): MIDI to endpoint 5, audio on 6, the screen stream on 7,
the feedback endpoint on 3 or 4; full speed stays the fallback.

## E183: USB's start of frame by interrupt (the USB plan's step 1) (2026-12-07, platform lane)

**The manual:** the controller's three interrupt lines (USB_INT0-2, peripheral IDs 52-54, HRM Table 5-3: SIC_IMASK1
bits 20-22, SIC_IAR6), USB_GLOBINTR routing each of the TX, RX and common sources to them (p26-102, reset 0x0111),
USB_INTRUSB's bits with SOF at bit 3, write 1 to clear (p26-107). The isochronous procedures serve each packet on SOF
(p26-33 to 26-37).

**The change** (`usb.c`, `jim_op1_usb_interrupt_start`, called by jimos-os after `jim_op1_usb_start`; the other
images still poll): USB_GLOBINTR routes only the common interrupts to USB_INT0, SOF is enabled beside TE-BOOT's 0x27,
and USB_INT0 is taken at IVG10. The handler alone reads and clears USB_INTRUSB once it runs, counts starts of frame,
and passes the rest (a reset, a suspend) to the main loop's poll, so neither can clear the other's news. GCC 14's
Blackfin back end fails with an internal error on an interrupt handler that calls nothing (leaf_function_p): the
handler calls its body out of line, saving every register (about 130 bytes of stack).

**On the unit:** `usb: starts of frame a second 999`; MIDI configured by the host as before; `jimos log`, `do`,
`screenshot`, `crash` and `run` work; audio late 0; `stack: least free bytes` 1348 idle with the belt engine (1708
without the handler). Disk mode wasn't entered (a computer mounting the drive writes to it); its configuration takes
the same reset path as MIDI's.

**Nesting the render, tried and dropped.** The plan had the USB handler preempt the audio render (the render's handler
with RETI pushed, GCC's `nesting`), so a start of frame would never wait behind it. On the unit that image crashed
1.8 s after start, twice, the same way: a misaligned access in the render's `channel`, the stack pointer 120 bytes
below the scratchpad. Nesting alone (the USB interrupt off) ran; the USB interrupt alone (no nesting) runs. The cause
wasn't found. Without nesting a start of frame waits at most a render (about 1.3 ms at the heaviest), so the
isochronous endpoints keep two packets queued (2 ms of lead) and time from USB_FRAME rather than counting interrupts.

## E184: The OP-1's master to a computer over USB audio (the USB plan's step 2) (2026-12-07, platform lane)

**The manual:** the isochronous IN procedure (HRM p26-33/26-34: ISO_T, packets loaded on SOF, double buffering for
packets of half the FIFO or less), TXCSR's bits (p26-115 to 26-119: TXPKTRDY 0, FIFO_NOT_EMPTY 1, UNDERRUN 2, FLUSH 3
(twice when double-buffered), ISO_T 14), endpoint 6's 1024-byte FIFO (Table 26-1), and anomaly 05000483.

**The device** (`usb.c`): the MIDI configuration gains a USB Audio 1.0 function. The audio control interface's header
lists both streaming interfaces (MIDI's, 2, and the new 3); an input terminal (the OP-1, stereo) feeds an output
terminal (USB streaming); interface 3 has alternate 0 (no bandwidth) and 1 (PCM, 2 channels, 16 bits, 44,100 Hz),
isochronous IN on endpoint 6, asynchronous, every frame, at most 192 bytes. SET_INTERFACE and GET_INTERFACE for it.
The render (IVG11) appends the master as the album records it (before the volume knob) to a 1024-frame ring in SDRAM;
on each start of frame (IVG10, E183) the handler loads as many packets as endpoint 6's FIFO has room for (two queued,
FIFO_NOT_EMPTY says which), 44.1 frames a millisecond by a tenths accumulator, one frame more or fewer when the ring
drifts more than 160 frames from 256 (a render adds 128 at once). The handler and the render never nest, so the ring's
two indices need nothing more. Since a handler now writes a FIFO, the main loop's FIFO reads (endpoint 0's setup and
data, MIDI's, disk mode's) run with interrupts off (05000483's workaround 2).

**The Mac:** System Information lists "JimOS 0.1.0" as an input, 2 channels, 44,100 Hz. Drum hits played on the unit
recorded at -18 dBFS peaks.

**Judging it: a frame count, and a recorder that keeps every buffer.** `jimos-os-usbtest` streams each frame's
number instead of the master (left the low 16 bits, right the high); `tools/usb_audio_check.py` lists every frame lost
or repeated. ffmpeg's AVFoundation input couldn't judge it: 10 s came back as 9.2 s, with 512-frame blocks (Core
Audio's buffers) dropped and swapped, though the first and last counts spanned exactly 441,000 frames; a larger
thread queue didn't help. `tools/macos/usb_record.swift` (AVAudioEngine's input tap on the named device, every buffer
in order, Core Audio's sample times checked for jumps) recorded 10 s as exactly 441,000 frames, and 60 s as 2,646,000
with the count unbroken from 0.755 s on: 2,612,720 consecutive frames, none lost or repeated. The first 0.7 s of each
recording had blocks about 11,000 frames apart swapped, with Core Audio's timeline unbroken: further apart than the
unit's 1024-frame ring could produce, so the recorder's start (`--from 1` skips it). **Ten minutes:** 26,460,000
frames, Core Audio's time unbroken, the count unbroken from 0.998 s on: 26,415,968 consecutive frames.

**On the unit:** 1000 starts of frame and 1000 packets a second, none empty, no underruns; audio late 0; the render's
cost 175 to 179 per mille; `stack: least free bytes` 1560. The codec's crystal runs fast of the Mac's clock: the
stream lengthened a packet 7.7 times a second (about 175 ppm), which is what asynchronous mode is for.

## E185: USB at high speed with MIDI and audio (the USB plan's step 5) (2026-12-07, platform lane)

**The rules:** a high-speed bulk endpoint's packets are 512 bytes (USB 2.0 5.8.3), so MIDI's bulk pair can't stay on
endpoint 1 (a 128-byte FIFO, HRM Table 26-1); an isochronous endpoint's bInterval counts microframes at high speed
(2^(n-1): 4 is every 8, a millisecond; 9.6.6); a high-speed-capable device answers the device qualifier and the
other-speed configuration (9.6.2, 9.6.4).

**The change** (`usb.c`): jimos-os asks for high speed (E182's HS_ENABLE) at every start. MIDI moves to endpoint 5
(1024-byte FIFO: 512 double-buffered), its packets 512 at high speed and 64 at full speed; its receive buffer takes a
whole high-speed packet. The configuration is built for the negotiated speed (the two MIDI endpoints' sizes and the
audio endpoint's interval patched in, their offsets checked at compile time), and the other speed's is the
other-speed configuration. Disk mode reconnects at full speed (its 64-byte bulk endpoint 2 isn't legal at high speed)
and back at the asked speed when it ends. The step-0 test image (jimos-os-hs) is gone: jimos-os is it.

**On the unit:** `usb: speed: high (HS_MODE 1)`, IOKit's `Device Speed = 2`, MIDI configured. The audio stream
(jimos-os-usbtest, 60 s with `tools/macos/usb_record.swift`): unbroken from 1 s on, 2,601,900 frames; 1000 packets a
second, none empty, no underruns; audio late 0. Starts of frame now come every microframe, 6875 of the 8000 a second
counted (some merge while a render holds the handler off); the audio's cost 179 to 183 per mille. MIDI both ways
(`tools/macos/usb_midi.swift`, CoreMIDI): the unit received 4 note-ons and 4 note-offs from the Mac, and the Mac received
the unit's keys. The developer commands as in E182. Disk mode wasn't entered (a computer mounting the drive writes to it).

## E186: The computer's sound into the OP-1 over USB audio: "usb in" (the USB plan's step 3) (2026-12-07, platform lane; the owner: a third fixed input)

**The manual:** the isochronous OUT procedure (HRM p26-36/26-37: ISO_R, bit 14 of RXCSR; on each SOF the waiting
packets taken, RXCOUNT bytes each, RXPKTRDY cleared; double-buffered), endpoint 6's receive side and endpoint 3's
128-byte FIFO (Table 26-1). USB 2.0 5.12.4.2: an asynchronous sink tells the host its rate on a feedback endpoint,
10.14 frames a millisecond at full speed, 16.16 frames a microframe at high speed.

**The core** (ABI 7 amendment, ADR 0012, the owner): `JIM_INPUT_USB` (2) beside the mic and the line in, the inputs
list's modules from `JIM_INPUT_MODULES` (3); `JIM_SOUND_IN_USB` in the HAL; the inputs list shows "usb in"; the samplers
test `>= JIM_INPUT_MODULES` for an input module; a platform without USB audio refuses it and the mic is used. The
simulator takes "usb in" as its scripted input. Five UI sessions chose the library by its row (2, now 3); `m5-inputs.png`
gains the row (looked at).

**The device** (`usb.c`): the configuration (267 bytes now, its length two bytes) gains an input terminal (USB
streaming) and an output terminal (the OP-1's input) in the audio control's collection, and interface 4: alternate 1
with isochronous OUT on endpoint 6 (asynchronous, its feedback on endpoint 3) and the feedback endpoint (3 bytes).
On each start of frame the handler takes every waiting packet into a 1024-frame ring and, when endpoint 3's FIFO is
empty, loads the feedback: 44.1 frames a millisecond plus a proportional and an integral term on the ring's distance
from 320 frames, at most a frame either way. The render (`audio_op1.c`), with "usb in" chosen, takes a half from the
ring as the input (no gain: it is digital), and only once 320 frames are there, again after any shortfall.

**Judging it: the frame count, looped back.** `jimos-os-usbtest` sends back, in place of its count, the frames the
render took from the computer; `tools/macos/usb_play.swift` plays a count into the unit while `usb_record` records what
returns. Every frame lost or repeated, in either direction or by the ring running dry, is a break.
- **The feedback as USB 2.0 says, 16.16 a microframe at high speed:** the Mac read it (endpoint 3's FIFO kept
  emptying) but didn't follow it. With it held to 0.05 frames a millisecond the ring drained, 330 frames to 121 in 100
  s, then short; free, the integral wound up to 0.7 and more and the ring still drained, about 2 frames a second, short
  every two minutes or so.
- **10.14 a millisecond in 3 bytes at high speed too:** followed. The ring held between 262 and 377 frames, the
  feedback near 44.12 frames a millisecond; three minutes looped with no frame lost or repeated (7,982,100 frames),
  no shortfall. So the Mac's USB Audio 1.0 driver reads 10.14 at both speeds; the endpoint says 3 bytes at both.

**In the real image:** a 440 Hz tone from the Mac (ffmpeg to the "JimOS 0.1.0" output, -48 dBFS) came in as the
input (`in 005B`, -51 dBFS with the stereo split) and, with the mic key's monitor on, in the master; audio late 0; the
render's cost 194 per mille with both streams running.

## E187: What the computer hears: settings' "usb out" (the USB plan's step 4) (2026-12-07, platform lane)

**The change:** a settings row, "usb out", master or input (white changes it, as the other rows; not saved, master at
start). The HAL's `jim_hal_usb_out` (JIM_USB_OUT_MASTER or _INPUT; -1 where there is no USB audio: the simulator
logs it, the benches and tests stub it); on the unit the render streams the input as the core heard it (the codec's,
or the computer's own with "usb in") in place of the master. Four UI sessions reach storage and the finder a row lower;
`settings.jss` turns the new row both ways; `settings.png` and `settings-tape.png` gain it (looked at).

**On the unit,** nothing playing and the mic not monitored, so the master silent: with "input" the Mac recorded the
mic's room noise (-63 dBFS peaks, -76 dBFS RMS); with "master", digital silence. Both directions at once: E186's
loopback ran them together. The tape alone as a third choice needs a tap after the tape in the core's audio graph:
still to do.

## SOUND29: the release checks (2026-12-07, platform lane; the owner: "a flashable image ready to go")

**`SOUND29.OP1`** (package sha256 210f6d6b…, image 2798a254…, main at e8feae7): since SOUND27, E178-E187 (Gears'
speed by level and pitch, the frame lock's pages measured, the chord at 42 by the split-phase encoder read, the tape at
rest, USB at high speed with MIDI on endpoint 5, USB audio both ways and "usb in", settings' "usb out", `jimos record`
in the simulator), the UI kit's blocks, Belt's and Toad's screens, and the Collage and Fabric prototypes. Checks, from
e8feae7: `check.sh --device --full` (103 host with 52 UI sessions, 87 Blackfin); the four nets from RAM (hang: "no
clean restart: hung, or power"; NMI: its NMIs counted, 2 by 10 s, then the same; crash: "misaligned data access";
stall: "the audio stopped for 2 s"), each back in the installed SOUND27 by itself; the bursttest (20 lines, every one
`amgctl 01F2 ppi 00080800`, the picture still); a dry run from RAM (mounted in 0.84 s, the setup restored, high speed,
0 late, stack least free 868 bytes, no crash); Collage and Fabric played on the unit (0 late, Fabric's present 15.8
ms); the emulator gate (the panel's 106 steps and the display's 27 values as TE-BOOT). Not installed: the owner's copy.

**Disk mode on this Mac, a problem found and not from this release:** from RAM, and the same from the installed
SOUND27, the Mac sent 46 commands, read no sector and ejected the volume 1.8 s after disk mode started (the unit's log:
"ejected: saving", nothing written). E159 had mounted it on 2026-12-06. Not explained yet: the Mac's own log isn't
readable from the tools here; a removable-storage policy, or a change since E159, are the leads.

## E188: The screen streamed over USB (the USB plan's step 6); the image half its size (2026-12-07, platform lane)

**The manual:** bulk IN at high speed is 512-byte packets on endpoints 5-7 (Table 26-1's 1024-byte FIFOs, double
buffering p26-14); a transfer ends at a short packet. The memory DMA's 2D mode with a signed Y_MODIFY walks rows down
through memory (HRM p6-80).

**The device:** the developer interface gains bulk IN endpoint 7 (512 bytes at high speed, 64 at full). Vendor request
14 (value 1 on, 0 off) starts the stream. When the computer wants a frame and the last has gone, the frame queued last
is copied into a buffer in `usb.c` with a 16-byte header ("JSCR", its number, its time in microseconds, width,
height) and the pixels column by column (RGB565), as the screenshot request sends them; a still screen sends one frame,
then nothing. The start-of-frame handler (IVG10, 8000 a second at high speed) loads one 512-byte packet when endpoint
7 has room. `tools/screen_stream.py SECONDS [--png LAST.png] [--frames DIR]` reads it (libusb).

**What the copy costs, measured on the unit with the tape rolling (the display at 42 a second without the stream):**

| The copy | Stream a second | Display a second | Audio late | Main loop a frame |
|---|---|---|---|---|
| The core, pixel by pixel (the frame is uncached; the video comes first on SDRAM) | 22.4 | 22 | 0 | 23 ms |
| Memory DMA, the whole frame at once (100 KB) | 42.2 | 42 | **397 in 10 s** (the render waiting on SDRAM) | 8 ms |
| Memory DMA in 16-column chunks, a chunk a pass | 33.8 | 42 | 0 | 8.5 ms in chunks |
| ... 2-column chunks, a frame a present overtakes dropped | 11.1 | 42 | 0 | |
| **... 8-column chunks, dropped when overtaken (kept)** | **21.1** | **42** | **0** | 8.7 ms in chunks |

The handler's loading costs about 3.5 ms a frame. Loading in 128-byte pieces made no difference to what's below, so
whole packets stay. **Open:** while the screen streams, the audio's render reads the codec's input within 4 words of
its DMA crossing halves more often (`audio: ... in xxxx/664` in 30 s; 0 without the stream, and 0 with USB audio
alone at the same interrupt rate): near-misses, not glitches heard, but a recording of the input made while the
screen streams could catch one. Not explained yet.

**The image half its size.** The copy's buffer first went in `.sdram_bss` and the image grew by its 100 KB, past the
1 MB a RAM run accepts (the installed SOUND27 refused the chunks): `.sdram_rodata` came after the zeroed sections in the
same ELF segment, so their zeros were in the file, as they had always been. op1.ld now puts `.sdram_bss` (and `.sdram`,
zeroed by crt0 with it, as the file's zeros had made it) after `.sdram_rodata`: jimos-os is 457 KB, was 981 KB; a RAM run
takes 1.1 s, was 5-6 s.

## E189: Disk mode's eject on this Mac explained; `jimos record` from the unit (2026-12-07, platform lane)

**Disk mode's eject (SOUND29's open problem): the Mac's lock screen, not JimOS.** The Mac's own log is readable after
all: zsh's built-in `log` had hidden `/usr/bin/log`. At 16:03-16:06, the three failed sessions: the disk created
(`diskarbitrationd: created disk`), fsck clean, then `loginwindow: CopySLMountApprovalCallback | DiskArb - Allow = NO
... calling DADiskEject`; the screen had locked at 15:47 (`startScreenLock: kLWLockFromDisplayDim`). macOS mounts no
removable volume while locked and ejects it: the START STOP UNIT the unit saw, with only the boot sector, FATs and root
read (the "read KB 0", which counts file clusters only). Unlocked, from the installed SOUND29, three sessions: mounted
(FAT16, `/Volumes/JIMOS`, 262 files and folders), listed, ejected, "saved: errors 0". Nothing to change on the unit;
disk-mode.md says to unlock first. Seen on the way: macOS logs `MODE_SENSE_06 failed` (task complete, status good,
our 4-byte header-only reply) and mounts anyway.

**`jimos record OUT.mp4 --target device --for SECONDS [--do "CMDS"]`** (the USB plan's step 7, `tools/device_record.py`):
`build/usb_record` records the USB sound and now prints its first sample's time on the computer's clock
(`AVAudioTime.seconds(forHostTime:)`, the same as `CLOCK_UPTIME_RAW`); one libusb handle streams the screen (E188) and
polls the log for its `input:` lines; `--do` sends events from a thread on the same handle. The frames' header time is
now the log's millisecond clock (`hal_op1.c`; it was the cycle counter, which wraps every 10.7 s), so the frames and the
keys share the unit's clock, mapped to the computer's by the least delay any frame arrived with. The first second of
sound is dropped (E184). The drawing is the simulator's (its frame with no key held, and with every key held, for the
lit boxes), the screen at 2x; ffmpeg muxes 30 frames a second. From RAM (main + this): 6 s with a script (synth, a
chord, drum, three hits): 152 screens, 16 key events; the chord's sound starts 0.8 s in and the drums 3.0 s, where the
script put them; the keys lit in the frames as held. Turns aren't drawn: the unit doesn't log them.

**Until Ctrl-C** (the owner, the same day): `--for` is optional; without it the recording runs until Ctrl-C. The
screens go to a file as they come (minutes of them won't fit memory), `usb_record` stops early on SIGINT or SIGTERM
keeping what it has, and the video's length is the stream's end less the sound's start. Against SOUND31: stopped by a
SIGINT to the tool alone, 6.4 s (159 screens, the four key events); to the whole process group, as a terminal's Ctrl-C,
5.7 s; no recorder left running either time.

**The OP-1's layout** (the owner, the same day): the recording's drawing (`platform/sim/main.c`, shared by
`device_record.py`) is now the unit's grid from the OP-1 guide v2.2 (§2 and the figure in §4), drawn plainly: 17 key
cells by 6 (128 px each; the video 2336 x 848): the speaker, the volume knob, help and tempo; the display over four
cells by two with the screen at 1.5x; the four encoders, two cells each; mic and COM; the mode keys, T1-T4, the
sounds and seq; lift/drop/split, rec/play/stop, left/right/shift; the keyboard's naturals two cells tall, the sharps
round above them. Checked in the simulator and from the unit (SOUND31).


## SOUND30: the release checks (2026-12-07, platform lane; the owner: the utility stack in, then an image)

**`SOUND30.OP1`** (package sha256 428be486…, image 0a2cd463…, main at 510dfd4): since SOUND29, E188 (the screen
streamed over USB, the image 457 KB), E189 (`jimos record` from the unit, the frames on the log's clock), the utility
modules (ADR 0015: the safe-area finder and the stack under settings' "utilities", the stack at 42). Checks, from
510dfd4: `check.sh --device --full` (104 host, 88 Blackfin); the four nets from RAM, each back in the installed SOUND29
by itself (hang: "no clean restart: hung, or power"; NMI: "watchdog NMIs: 2" by 10 s, then "no clean restart"; crash:
"misaligned data access"; stall: "the audio stopped for 2 s"); the bursttest (22 `burst on` lines, every one `amgctl
01F2 ppi 00080800`); a dry run from RAM (mounted in 0.85 s, the setup restored, high speed, no warning, 0 late);
utilities: the safe-area finder logged `safe: left 0 top 0 right 316 bottom 146 rect 0,0,317,147`; the stack turned
for 10 s: 422 frames (42 a second), draw mean 6.6 ms, frame wall max 12.1 ms, 0 late; the stack's least free bytes
324 (656 before it opened: 332 for it); the emulator gate (the panel's 106 steps and the display's 27 values as
TE-BOOT). Not installed: the owner's copy.

## SOUND31 (2026-12-07, platform lane; the owner: "make a sound 31 ... skip the safety")

**`SOUND31.OP1`** (package sha256 dea2d959…, image 468384 bytes, main at fd51fad): SOUND30 and the stack's fix
(b8428f3: box()'s arrays static; ADR 0015's note after). The owner skipped the nets and the bursttest; the change is
modules/stack only, and SOUND30's nets passed on the platform code it shares. Checks: `check.sh --device`; this image
from RAM (b8428f3's build): the stack open and turned 10 s, least free bytes 556 (SOUND30: 324), 42 a second, 0 late;
the emulator gate. Not installed: the owner's copy.

## E190: The screen stream at the panel's full rate; an I²C timeout that wasn't (2026-12-07, platform lane)

**The problem (the owner):** recordings went to a few frames a second on a busy page (the tape recording). E188 copied
a frame for the stream 8 columns a main-loop pass (40 passes a frame): on a busy page the passes were long, the copy
outlasted the frame and was dropped (a present drawing into it), nearly every time.

**The manual:** memory DMA stream 1 (0xFFC00F80/0xFFC00FC0) has the lowest DMA priority (HRM rev 1.2 p6-7); DMAEN
cleared stops a channel (p6-27). USB DMA (pp26-31, 26-94, 26-143 to 26-148): mode 1 loads a bulk transfer's packets
as the FIFO has room, TXPKTRDY set by AUTOSET (TXCSR bit 15; DMAREQ_ENA bit 12, DMAREQMODE bit 10); channel 7 at
0xFFC03CE4; USB_DMA_INTERRUPT 0xFFC03C00, its bit polled (USB_DMAINT left masked).

**Built:** the copy is started by the start of frame (IVG10, 8000 a second; a hook usb.c calls, as the diagnostic
images link usb.c alone) on memory DMA stream 1, a chunk of 8 columns as soon as the last ends; the main loop only
starts a copy, at the present that queues the frame, and the start of frame starts the next as one ends. Two stream
buffers in usb.c: one sends while the next copies. At high speed the frame's full packets go by USB DMA, 1 KB (two
packets) a start of frame; the last, short packet by the core. The core touches a buffer only in its header's line
and its last line, so only those two lines' cache is flushed (the whole 100 KB at full speed, where the core loads
every packet).

**Measured** (from RAM; Gears with a chord held: the screen at 42 a second; without the stream the audio's worst
block 405-418 per mille):

| Version | Stream fps | Display fps | Audio worst block | Key reads failed /10 s |
|---|---|---|---|---|
| Copy from the start of frame, the core loading the FIFO | 22.8 | 23 (FIFO loading 4.4 ms a frame) | 442 | 3 |
| + USB DMA, the whole frame at once | 32 | 42 | 754 (1 ms bursts on SDRAM) | 3 |
| + USB DMA 1 KB a start of frame, the copy started at the present | 31 | 42 | 431 | 5 |
| + no gap between the copy's chunks, the next copy started by the start of frame | **42.2** (0 dropped) | 42 | 431 | 5-10 |
| + the I²C fix below | **42.1** (0 dropped) | 42 | 435 | **0** |

A gap of one start of frame between chunks was worse all round (32 a second, the display at 31-33). Copy 64 starts of
frame a frame (8 ms), sending 107 (13 ms), overlapped; 0 late throughout; a still screen streams one frame.

**An I²C timeout that wasn't:** twi.c's `wait_for` read the status, then the clock; an interrupt between the two
longer than the 2 ms limit (the render and the start of frame, slower under the stream's DMA) made a finished
transfer a timeout: a key read lost (the "keys: read failed" lines, also seen under Collage's load). Now the status is
read once more when the time is up. Reads only; nothing written changes (SAFETY.md S4 untouched).

**The recording, sharper, frameless, with turns** (the owner, the same day): the screen was drawn at 1.5x (columns
alternately one and two pixels wide) and x264's 4:2:0 colour, at half resolution, smeared it. Now the drawing's cells
are 164 pixels (the video 2948 x 1064) and the screen is at 2x at even coordinates, so each pixel is a 2 x 2 block the
half-resolution colour lines up with; `--frameless` (either target): the screen alone at 4x (1280 x 640). The unit now
logs turns (`keys.c`: "input: enc1 turned +3", summed, a line an encoder at most every 100 ms; those sent over USB too),
and the drawing turns each encoder's pointer 15 degrees a detent and lights it for 150 ms. On the unit (main at
a42e14b plus this, from RAM): blue +4, green -3, orange +6 drawn at 60, -45 and 90 degrees; frameless sharp.

## SOUND32 (2026-12-07, platform lane; the owner: "the bug fixes and the new recording stuff ... ready to flash")

**`SOUND32.OP1`** (package sha256 d790f6b5…, image 8309e21a…, main at c82fce9): SOUND31, the bug-fix lane's six
(82d0e12..a42e14b: the tape's count-in, the sequencers on the clock's grid, centred synth voices, the metronome remap,
the key icons, the sequencer key, Fabric at the top), E190 (the screen stream at 42 a second, the I²C timeout fix), and
`jimos record`'s turns. Checks: `check.sh --device` (104 host, 67 Blackfin); a dry run from RAM (mounted in 0.84 s,
the setup restored, high speed, no warning, 0 late; recorded twice from it, the stream 0 dropped, turns logged; the
stack's least free 404 bytes while streaming, 760 before); the emulator gate. The nets skipped (the owner: big
milestones only). Not installed: the owner's copy.

## E191: No pop at a take's edges: the tape's recording fades in and out (2026-12-07, tapepop lane)

**The problem (the owner):** "pops at the start of audio when recording into the tape."

**The cause:** recording wrote old audio plus the input from its first sample to its last (`rec_moved`, `rec_write`),
so a sound already playing when recording started (a held note, a steady drone, the line in) began the take with a
step the size of the input at that instant, and ended it with another where recording stopped: on playback, a pop
at each edge of every take. Over silence the take jumps from 0; punched in over a take, from the old audio to old +
input. Not stale memory: the take isn't in the table until committed, so playback reads the old audio until then, and
the pool is written before it is read. Overdub keeps the old audio whole, so only the added input has an edge.

**The test (`test_tape`, `test_no_pop_at_the_takes_edges`):** a 441 Hz sine at 12000 (its steepest step between
samples 754) runs into the tape throughout; recorded from a stopped tape at 1000 for 0.1 s, then punched in over that
take while playing (rec held from 2000 to 4000) at another phase. Playback's largest step between samples, from frame
500 (after play's own motion fade-in): before the fix **8746** both times; after, **753** (the sine's own) and
**1138** with the punch (the two sines' sum allows 1508).

**The fix (modules/tape/tape.c):** a linear fade, 128 samples (2.9 ms), fixed point, at each end of a recording:
- **In:** the input (after the record level) times n / 128 over the recording's first 128 frames (`rec_fade`, in the
  state's padding: the size is unchanged).
- **Out:** at the commit that ends a recording (stop, a punch let go, the loop's end stopping it, a jump, the pool
  full), its last 128 samples become old + (written - old) x k / 128, k from 0 at the last sample, the old audio read
  where the take lies (the table doesn't hold it yet): the take meets the old audio exactly. Linear is right here:
  overdub adds, so only the input fades and the old audio never dips.
- **Not faded:** a commit where the input goes on (the tape turning round, each pass of a loop overdub or a punch
  round a loop): no dip at the loop's seam.

**Goldens:** no audio golden holds a recording (53 sessions pass unchanged). `test_tape`'s exact expectations of what
plays back (the ramp forwards, reversed, overdubbed, the region lift, both count-ins) now include the fade (`faded()`),
and pass bit for bit.

**Cost (simulator, compiled code):** `bench_tape` recording 1369.0 to 1384.2 cycles a frame (+1.1 %; the per-call
fade branch is 6 instructions, the rest is code generation); playing, stopped and the others unchanged (1038.9,
97.0). Each end of a take reads 128 old samples once.

**Still to hear on the unit:** the coordinator's device check (a held note recorded, punched in and out, played back).
Not changed: play from a stopped tape fades the tape's sound in by its motion, a step of an eighth a block (8
blocks); a softer, separate edge, heard on any play, not only recording.

## E192: Opto, a leveling compressor, and Filter, a multimode filter (2026-12-07, optofilter lane; the owner: "great for bus compression", "utilitarian but fun")

Two effects (`modules/opto`, `modules/filter`), simulator only, no unit. Both have their page as the UI kit's blocks
under a picture (`visual`), a control step every 16 frames counted in the state (block-size invariant: goldens equal
at blocks of 1, 7, 32 and 64), and the stereo work split a side at a time inside each step, as the drive's channels.

**Opto** (blue reduction, green gain, white mix, orange compress / limit; shift + green tube). Feed-forward on the
louder side's power (5.8 ms); in dB at the control rate a soft-kneed curve (compress 3:1 over a 10 dB knee, limit 12:1
over 4 dB; the threshold +4 dBFS down to -46 dBFS); then the optical cell: an attack of about 6 ms, faster for bigger
jumps, and a two-stage release, 60 ms down to a memory that charges to half the reduction in 400 ms and fades over
2 s. tests/test_opto.c: 20 dB more in gives 2.16x out compressing (6.7 dB), 1.21x limiting (1.7 dB); 300 ms after a
1.5 s burst a probe tone is still held down more than 2 dB, after a 50 ms burst under 2 dB. The tube: an even term
(tube/5 y^2, then a 6.9 Hz DC blocker) and a blend towards q31_soft_clip, both in 16 bits. Rendered through the
simulator (Gears' chords, `jimos-sim --wav`, tools/audio_stats.py): at reduction 83 the quarter-second RMS stays
within -25.1..-27.2 dB where the dry runs -24.2..-34.6; no clipped samples. Picture: the reduction's knob, a VU meter
whose needle shows the reduction (smoothed 80 ms, pivot below the window), the gain's knob, the switch.

**Filter** (blue cutoff 20 Hz - 13 kHz, green resonance Q 0.5 - 25 exponential, white mode low -> band -> high, orange
envelope 0 - 5 octaves; shift + blue drive 0 - 24 dB, shift + white mix). jim_svf_step at half scale; the band output
scaled by 1 + k/2 so the morph holds its loudness; q31_soft_clip in and out, so a ringing peak rounds off at full
scale (tests/test_filter.c: a full-scale sine at the cutoff at Q 25 crosses zero as often as the input). Picture: the
response, from the analogue prototype in fixed point (log frequency, +24 to -36 dB), in blue, extra points about the
cutoff for a sharp peak; a green ring at the peak, faded in with the resonance; with the envelope, the response at the
control's cutoff faded behind and an orange line to the cutoff heard; the line thickens a little with the level.

**Cost** (bench/bench_effect.c, simulator cycles a stereo frame, a 32-frame block; the drive 227): opto 227 wholly wet,
259 half wet; filter 352 at its defaults (no drive, wholly wet), 420 resonant, driven and following. Wholly wet and
undriven are decided a control step at a time (the mix and the drive settled) and skip the crossfade, the clipper
before and the make-down after. Measured with the colours in 32 bits and both sides in one loop, they were 328 and
505: the loop spilled.

Open: the unit's drawing time for both pictures (docs/drawing.md's `display: frames` line) and the cycles on the unit.

## E193: Sink and Hot Tub, two new synths (2026-12-07, synths lane)

**Sink** (modules/sink): hard sync, a master restarting a slave (sync 0-36 semitones, a sweep envelope up to 36 more),
the slave saw to triangle, the master mixable under it, a state-variable low-pass. Both of the slave's steps (its own
wrap and the restart) are smoothed with the two-sample polyBLEP, the slave running one sample late so the sample before
each step can take its half of the correction. A note at C6, sync 22 semitones, against a naive sync at the same
pitches (a host render, Hann window, 8192 points): the energy away from the harmonics (aliasing) **-38 dB** under the
harmonics', the naive **-10 dB**. A synced wave isn't centred, so the output has a 14 Hz high-pass.

**Hot Tub** (modules/hottub): three saws (two detuned) and a sub square into a four-pole ladder low-pass (one-pole stages,
a sample's delay round the feedback, a soft clip at the input), with its own envelope; lo-fi drifts each voice's pitch
(a random walk to 40 cents, wow to 12), then holds the output for up to six samples and cuts it to 7 bits.

Simulator cycles a sample a voice (bench_sink_hottub, instruction-level: no cache or SDRAM model; on the unit a module
runs from SDRAM through the cache, E109), sustain, against Gears in the same run:

| engine | held4 | held8 | high8 | worst8 | held8 budget |
|---|---|---|---|---|---|
| gears | 167.1 | 160.9 | | | 14.1 % |
| sink | 191.2 | 185.9 | 194.5 | 228.9 (master in, sync and sweep at the top) | 16.3 % |
| hottub | 210.4 | 205.4 | 215.5 | 255.8 (detuned pair, sub, lo-fi at the top) | 18.1 % |

Hot Tub first measured 254.3 (held8): one loop for the ladder and the panning spilled registers (E8). The ladder and
the panning in loops of their own, the drive folded into the level's ramp and the make-up into the pan gains, and the
centred voices (all but unison's) summed once into both sides took it to 205.4 (Sink 199.1 to 185.9 the same way).
The screens (bench_sink_hottub_screen, eight notes, every part showing, list and strips): Sink 1.49 M cycles (3.7 ms in
the simulator), Hot Tub 1.67 M (4.2 ms); about 5.6 and 6.3 ms on the unit at docs/drawing.md's 1.3-1.5x, under the 15
ms for 42 a second. Not yet measured on the unit.

## E194: Bricks, an FM synth (2026-12-07, fm lane; the owner: a proper FM synth, a hand building with toy bricks, side on)

**What:** `modules/bricks`, four sine operators (phase modulation, the sine table interpolated) in six stackings:
stack (4 on 3 on 2 on 1), branch (2 and 3 on 1, 4 on 3), 3 into 1, 2 + 2, 1 into 3, parallel; operator 4 feeds back
on itself (the mean of its last two outputs). Blue the algorithm (a choice), green the depth (the index, squared on the
knob, up to two cycles of phase at a modulator's full level), white the modulators' ratio (0.5, 1-12, a choice),
orange the feedback; with shift, detune (up to 30 cents, the operators spread), mod decay and mod sustain (the
modulators' envelope, 20 ms to 4 s), top ratio (operator 4's, harmonic or not: 1.41, 2.5, 3.5, 14). The index falls
from C4 up and grows with the velocity. The shared voice (T2) plays the carriers' amp envelope. A one-pole high-pass
(14 Hz) on the output takes out the DC a ratio of 1 leaves. Six presets (tower, e.piano, bell, bass, organ, brass).

**The screen** (`draw()`, docs/drawing.md): the operators are toy bricks seen side on, 1 blue, 2 green, 3 white,
4 orange; a brick resting on another modulates it, bricks side by side on the plate (blue: the algorithm's) are heard.
A modulator's studs are its ratio (a half stud between harmonics), its height the depth (at rest, the sustain); the
carriers light with their level and the modulators swell as a note strikes and settle as the index decays; a loop
round the top brick is the feedback; detune pushes the bricks out of line. A hand (a warm tan, no encoder's) holds the
top brick above its place and presses it home as the sound gets louder. Mod decay, which the picture doesn't show, is
named in words top left while it turns. Goldens: `tests/ui/golden/bricks-*.png`.

**Numbers** (`bench_bricks`, simulator cycles, a 32-frame block past the attack, everything up: full depth, feedback,
detune): 8 voices 44 800-48 700 a block (15.4-16.7 % of the budget, 175-190 a sample a voice) against Gears' held8
41 170 (14.1 %, 161); 4 voices 23 400-25 300 (8.0-8.7 %) against Gears' 21 389 (7.3 %); silent 1 888. Compiled code,
in L1 on the unit E11's rule says within about 1 %; not measured on the unit. Getting there: one loop an operator over
the span (in registers), the carriers adding straight into one mono sum shifted 3 bits down (no per-voice output
pass; unison's voices alone spread into a side difference), 16 x 16 multiplies through `q15_mul_q31`, the operators'
buffers in the host's audio scratch (384 bytes off the stack the audio interrupt shares with drawing). The screen with
eight notes: 987 k cycles a frame (list and 8 strips), about 2.5 ms; the unit runs drawing 1.3-1.5x that. State 1408
bytes (the host's), inside the synth's 1536-byte fast share.

**Audio** (`jimos-render chords`, `audio_stats.py`): every stacking -22 to -20 dB rms, peaks -13 to -7 dB, no
clipping, DC under -40 dB in any quarter second (before the high-pass a ratio of 1 put up to -13 dB of DC in the
3 into 1); unison's voices spread (correlation 0.35-0.9). Not listened to: the owner's ears are the test.

## E195: FWFFT, a spectral effect, and Moon, a tape echo (2026-12-07, the fftmoon lane; the owner's two asks)

**The asks.** "FWFFT": an effect doing "crazy digital FFT things", its picture stacked spectrum lines. "Moon": a
simple tape echo, its picture a full moon rising from the bottom edge with small astronauts, one per echo, running
across its horizon. Both `JIM_MODULE_EFFECT`, the standard page (the UI kit's blocks under a `visual`), registered
after the reverb.

**FWFFT** (`modules/fwfft`): overlap-added short-time transforms of the mono input, 256 points every 128 frames,
sine windows in and out (their squares sum to 1 at this overlap), the forward transform (`jim_fft_real`) and the bins'
work on the hop's boundary, the inverse (`jim_ifft` of 128 points and the real-input unpacking, written in the
engine) half a hop later: a 64-frame chunk carries one half, never both. Each bin as a level and an angle by a
12-step CORDIC (masks, not branches: 2/3 the branchy 16-step's cycles). Blue: smear (the level's one-pole, live to
about 3 s), a click freezes (levels held, each angle turning as it last did: a phase vocoder's). Green: shift (every
bin by -48..+48, +-8 kHz: harmonics stop being harmonic). White: gate (a share of the loudest bin, -63 to -3 dB, a
soft knee with no division). Orange: mix. Shift: phase (as heard, a robot at the middle, a whisper at the top),
scramble (bins swapped up to 32 away, rolled again every 23 ms), crush (runs of up to 24 bins share a level). The dry
is delayed as the wet is, 320 frames (7.3 ms), so a half mix doesn't comb.

- At rest it is transparent: a 988 + 165 Hz pair comes back within -74 dB worst case (the DC bin passed through; with
  it zeroed, a frame's mean was lost: -46 dB at 1 kHz). The robot is odd about the frame's middle: lined up as even
  pulses, the synthesis window left a DC of -35 dB; now -73.
- The picture: every 20 hops (58 ms) the loudest level in each of 28 log-spaced bands becomes a line (51 dB of range),
  12 lines (one fading in at the front, one out at the back) moving back smoothly by audio time, each hiding those
  behind with `jim_fill_path_solid` under a 1.25 px white stroke; three points ease each end into the flat line. A
  corner only where the line bends, every piece under 128 px and the flat ends on whole pixels: otherwise the thin
  strokes' joints and the filler's 128-px split showed as faint vertical seams.

**Moon** (`modules/moon`): a tape in bulk (Q31, 1 s and the wobble's room: 179 KB) with heads at 1/3, 2/3 and all of
the time (white chooses: 1, 2, 3, 1+2, 2+3, 1+3, 1+2+3), each read in a burst a 16-frame sub-block. Wow as a share of
the time (1% at most, 0.5 and 0.83 Hz), flutter as frames (5 at most, 7.1 Hz), worked out once a sub-block and
interpolated. The record head writes clip(drive x lowpass(input + feedback)) / drive: quiet echoes as loud at any
drive, loud ones squashed; the loop's lows taken out (55 Hz); the feedback (0-1.15) times 1/(n x the heads' gain) so
heads in step loop back as one. Past about 0.9 it sings on by itself, bounded by the clip: -13 dB rms on the chords,
-9 dB at full drive and wow from noise. Spread pans heads 1 and 2 apart. The slower controls glide a step every 16
frames counted from the first frame (block-size invariant); the mix and the heads' gains ramp per frame. The picture:
the moon, a few stars, an astronaut a head (a helmeted runner: legs bent at the knee, a pack) running laps over the
horizon at a pace from its echo's time while its echoes sound, standing dimmed when they don't, fading with its head;
green copies behind it, one more for each quarter of the feedback.

**Cycles** (`bench_effect`, simulator estimate, a 32-frame block in place; a block is 290,249 at 400 MHz):

| Effect | Cycles a frame | Per mille | Worst block |
|---|---|---|---|
| drive, defaults | 227 | 25 | 7,269 |
| delay, defaults / ping-pong + wow | 149 / 347 | 16 / 38 | 11,105 |
| reverb, defaults / size gliding | 438 / 772 | 48 / 85 | 31,976 |
| **FWFFT**, defaults / everything on | **1,416 / 1,500** | **156 / 165** | 127,226 (the forward half) |
| **Moon**, defaults (two heads, wow) / three heads, full wow | **371 / 460** | **40 / 50** | 14,967 |

FWFFT per hop: the forward transform 58k, the inverse 47k, the CORDIC 25k (all bins), the rest about 50k; the
transforms are core/dsp's (bench_fft). Moon was 712 a frame with per-frame glides and the wow's sines every frame.

**Tests:** `tests/test_fwfft.c` (transparent at rest, the dry exact at mix 0, freeze holds within 6 dB and lets go,
shift moves a tone 10 bins, wild settings run, no bulk passes through, golden 0x2253e539, block sizes 1, 7, 16, 32,
512 and the scratch in bulk identical), `tests/test_moon.c` (each head's echo on its frame and within 2 dB, the loop
dies at 0.49 and sings bounded at the top, heads change without a click, short and no bulk, golden 0x62babcab,
invariance), `test_relocate`, sessions `tests/ui/fwfft.jss` and `tests/ui/moon.jss` (goldens looked at). The effects
list's and the stack's goldens changed with the catalogue (two more effects; the stack's 25 towers).

**Not done:** no device check (simulator only): on the unit the bulk's arrays are SDRAM, so FWFFT's figure will be
higher than the simulator's; its draw cost (12 lines of 34 points, 11 solid fills) is unmeasured. The inverse real
transform belongs in core/dsp (a second module needing it should move it there, with tests).

## E196: Chef (a four-band saturator) and Halo (a lush reverb with a shimmer) (2026-12-07, chefverb lane)

Two new effects (the owner's asks), simulator only, no unit.

**Chef** (`modules/chef`, `org.jimos.chef`): the sound split at 200 Hz, 1 kHz and 4 kHz by three complementary SVF
lowpasses (each band is what the split before left minus its lowpass, so the four sum back to the input exactly: with
every band off the output is the input but for the DC blocker). Each band: a gain (-12 to +30 dB, "heat"), the cubic
soft clip made lopsided by a bias (warmth: even harmonics, as a triode), the bias's DC taken out, and a level match
comp = sqrt(1 + (0.1 G)^2) / G: unity small-signal gain under the knee, a fixed level once it clips. Measured (host,
`tools/audio_stats.py`): gears' chords -24.1 dB rms in, -24.0 at the defaults, -23.9 with every band at half heat,
-21.3 at full (brighter: centroid 1.4 kHz to 2.4 kHz); a sine at -18 dBFS within 3 dB at full heat in any band; a
full-scale sine squashed by up to 15 dB at full heat. A first try compensated by gain^-0.85 alone: loud bands came out
20 dB down; a second glided the gain and its match separately and swelled 10 dB in between (now the control glides and
both are looked up from it). The high band's output passes a lowpass that closes with its heat (open to about 11 kHz).
Controls: blue low, green mid, white hi-mid, orange high heat; shift warmth, tone, mix, level. Picture: four pans in the
encoders' colours (skillet, wok, small pan, griddle), flames as tall as the heat, and sizzle (bubbles, steam, the
griddle's sparks) from each band's level times its gain, smoothed over 0.2 s, in octaves against the knee.

**Halo** (`modules/halo`, `org.jimos.halo`): pre-delay (to 200 ms), four allpass diffusers, an eight-line FDN (prime
lengths 1399-4457 frames times 0.35-1) mixed by the 8x8 Hadamard matrix (adds only; the 1/sqrt 8 folded into the gains),
a one-pole damping per line, gains for an exact RT60 (1.2 s to 18 s, "space" with the size), half the lines drifting
(0.13-0.43 Hz, up to 20 frames: motion) against metallic ringing, the two sides two more rows of the matrix (free).
Shimmer: the tank's left side band-passed (150 Hz-5 kHz) into a ring read by two heads at double speed, triangle
windows half a window (46 ms) apart, fed back into the diffusers. Without the 150 Hz highpass the shimmer loop held DC
(an octave up, DC is DC) and ran away to full scale after 6 s at the longest space; with it, every setting decays
(tested 10 s at the extremes). Measured: RT60 within 15% of the set 1.2 s and 4.65 s (Schroeder T30, motion off); the
sides' correlation under 0.5; frozen within 1 dB for 30 s; the octave -21 dB under a held sine at full shimmer.
A first damping range (one-pole a = 0.16-0.86) cut 5 kHz by 9 dB a second even at its brightest: now a = 0.45 to open.
Picture: rings in perspective born at the middle, travelling out with the tail's level, fading sooner when dark,
reaching as far as the space; white sparks on them with the shimmer; still when frozen.

**Cycles** (`bench/bench_effect.c`, Blackfin simulator, 32-frame stereo blocks, no SDRAM model; the budget is 9070 a
frame): reverb 438 (defaults), chef 981 (defaults), 1084 (full heat), 622 (all off); halo 994 (defaults), 818 (motion
off: the lines read whole), 1244 (shimmer on, space gliding). After two passes: halo was 1305 (all eight lines drifting,
the sides summed per line, the shimmer's heads always read); chef 1067 (the finish's tone, mix and level always run).
Both are about 2x the reverb: the next places to look are Chef's three SVF splits (about 300 a frame) and Halo's
per-line damping (about 180). Not measured on the unit.

**Not done:** listening (renders checked by numbers only); the unit's cost (SDRAM bursts: Halo moves 13 rings of 16
words a sub-block, the reverb 9); oversampling (Chef's top bands alias when driven hard, as the drive does).

## E197: 0.1.1, the overnight modules, run from RAM on the unit (2026-12-08)

`JIM011.OP1` (package sha256 988de392…, gate passed) run from RAM over the owner's setup: "JimOS 0.1.1 started", the
store mounted, "live: setup restored", 0 late. FWFFT, the heaviest new effect, added to the synth's chain with no notes
played (an FFT every hop runs regardless): **190 per mille on the unit** against 156 in the simulator (its rings and
bins in SDRAM, as E195 expected), all modules 471, 0 late, stack least free 564 bytes (864 before it). Its page drew
(the stacked lines, flat with no input). Then deleted from the chain (the pop-up, orange click): the setup as before,
all 277-284. The two "less big memory than it asked" warnings at start are the tape's and the recorder's, before any
new module. Not yet on the unit: the synths' and the other effects' sound and frame times, by ear and with notes.

## E198: The jacks detected (2026-12-08)

**Where.** The stock firmware knows both jacks ("Cable in audio in jack detected!", "jackin", "jackout" in its strings).
Not on a key expander: with 0.1.1 installed, which logs every change of their unused pins, a cable in and out of each
jack changed none. Not a GPIO: the stock's only GPIO input is PG0, the key interrupt (E33). Expander 0x27 (an
MCP23008, E84) has two pulled-up inputs no LED uses, GP6 and GP7 (the stock set-up: IODIR bits 7-6, GPPU 0xC0), and
the stock code reads its GPIO register (E84; on the bus in E52's capture).

**Change (a read only).** `twi_reads.def`: 0x27 register 0x09 (GPIO), one byte, source E84 (S4: the stock's own read).
`keys.c` reads it in the background scan (a sixth turn: every 100 ms) and logs each change of GP6 and GP7; its state in
SDRAM.

**Result (unit, run from RAM, twice).** At start both 0 (GPIO 0x3F). The owner plugged a cable into the output jack,
pulled it, then the input jack: GP7 1 (0xBF) for 3.4 s then 0, then GP6 1 (0x7F) for 4.1 s then 0; the second run the
same (2.6 s, 2.0 s). **GP6 is the input jack, GP7 the output jack, 1 with a cable in.** The first RAM run never came
back on USB (its send took 56 s, the second 4.4 s; no crash recorded); the owner restarted the unit and the second run
was fine.

**Not done:** acting on it (the input switching to line when a cable goes in; the speaker muted with the output
plugged, which the hardware may already do); a HAL call for the core. One RAM run logged "store: no storage" at start
(seen once, not followed up).

**Acting on it (2026-12-08), as the core's signals (ADR 0017).** `jim_hal_jacks()` reports the jacks;
`jim_hal_speaker(on)` switches the amplifier (register 1: 0x43 on, 0x03 EN off, TPA2028D1 data sheet SLOS660C,
Table 6, p. 27, and section 9.4.2, p. 25; both TE-BOOT's values, E3). The core feeds the jacks signal once the setup
is restored; its effects make a cable in the input jack the line in (from the mic), out again the mic (from the line
in), and turn the speaker off while the output jack holds a cable. The owner tried the first version on the unit (run
from RAM): the speaker went quiet with headphones and came back, the input followed the cable. With the inputs list
open the list looked stale (its cursor stayed on the line in): the owner asked for one reactive mechanism in the core
rather than a page's patch, hence ADR 0017. `tests/ui/jacks.jss` (the simulator's `jack [in] [out]`),
`tests/test_signal.c`.


## E199: A still screen isn't played again: the frame's list compared with the shown one's (2026-12-08, screen lane)

**Why.** 0.1.1 on the unit with the owner's setup (Gears; the drum sampler with drive and FWFFT; the tape; master drive,
opto and reverb; audio's interrupt 45-53 % of the processor) switched between 42 and 21 frames a second:
`display: frames 214, present mean us 23039, draw mean us 21501 (list 8096, play 13404, sums 1285, copies 75, keys
143, words 14304), blocks mean 0`. Reading the line: `list` is the list written (the page's draw(), wall us), `play`
the list played into the 8 strips, `sums` the blocks' checksums, `copies` the changed blocks' memory DMA, `keys` the
encoder reads between strips; **`words` is not a time** but the list's length in 16-bit words (28 KB, Gears' size).
**`blocks mean 0` is the clue: nothing on the screen changed**, yet 21.5 ms of drawing went into it 42 times a second.
A page whose module says it is animating while its picture stands still: in the simulator (a probe of each present's
pixels, not kept) Gears drew 109 of 171 frames of its session identical to the one before, at 8-12 K words (its voices
still on after the sound has gone, a turned part's pause); the drum sampler 22 of 60, the tape 76 of 193.

**Changed** (general, the display path): `jim_list_same(a, b)` (jim/gfx.h, core/gfx/src/list.c): two lists are the
same frame when neither overflowed, their words are equal and neither holds an image (its pixels are read through a
pointer when played, and may have changed); it stops at the first word that differs. A text's last word had a spare
byte left as the buffer held it: now zeroed, or the same text could compare different. The unit (`hal_op1.c`) keeps
two lists, this present's and the shown frame's: a list word for word the shown one's (played, every block copied, no
copy failed) is not played, checked, copied or swapped; the panel keeps showing its frame. The `display: frames`
line now says how many: `frames N (same M), ...`. Pixels are unchanged by construction (every golden, 63 sessions).
Tests: `test_gfx_path`'s `test_same` (garbage in both buffers, a changed colour, a shorter list, an overflow, an
image, empty; without the spare byte zeroed it fails).

**Simulator** (`bench_os_frame`, new column "E199 two lists"; cycles a frame; a page's frames include the shell's own
presents, so even a moving page shows some not played):

| Page | List played (before) | Written and compared, not played | Compare's cost |
|---|---|---|---|
| Gears, at rest (16.5 KB list) | 1,734,030 | 835,301 | about 39 k (0.1 ms) |
| The tape, stopped | 469,353 | 163,067 | |
| The mixer | 226,072 | 52,959 | |

A still Gears frame: 1.73 M -> 0.84 M cycles (-52 %). A frame that changed pays the comparison only up to its first
differing word. L1 unchanged (the lists are in SDRAM: 64 KB more there, in the write-back
page).

**On the unit (to measure):** the same still page's present should drop from 23 ms to about the list's 8-9 ms, and the
lock hold 42 (`frames a second: 42` and no step to 21; `(same N)` close to the frame count; `blocks mean 0`). A page
that really moves (Gears turning with a chord) is untouched by this: at this audio load its frame was 18.5 ms wall at
41 % audio (E181), so about 23 ms at 53 %: borderline. Still to do if that one drops to 21: fewer instructions in
Gears' moving frame, or Gears' `animating()` false while its picture is still (saves the list's 8 ms too).

## E200: The stack's worst case, checked, and brought under the margin (2026-12-08)

**Why.** On the unit, the owner's setup (gears; the drum sampler with drive and FWFFT; tape; master drive, opto and
reverb) left the 4 KB stack 92 bytes free (`stack: least free bytes`, E166); the 0.1.1 dry run, 564; 0.1.0, 864. An
overflow inside the audio interrupt writes over L1 below the stack.

**The check** (`tools/check_stack.py`, `tools/stack_calls.json`; the plan docs/plans/audio-stack.md, built). The
Blackfin build now compiles with `-fcallgraph-info=su` (root CMakeLists.txt; `jimos-os.ldr` byte-identical with and
without it, GCC 14.2). The checker reads the `.ci` files of the image's own objects (`ninja -t commands`), joins the
call graph, and finds the deepest path of the main loop and of each interrupt handler.
- **Frames from the prologues, not the compiler's figure.** `-fcallgraph-info=su` on the Blackfin leaves out the saved
  registers, RETS and FP and the outgoing argument area: `main` 584 said, 660 pushed (28 saved + `LINK 624` + 8);
  `draw_scene` 572 / 648; `jim_os_audio` 52 / 120. 60-80 bytes a function, about 700 over a deep path: the compiler's
  sum (3328) was below what the unit used (4004). The checker reads each function's prologue in the disassembly
  (the symbol table puts each static function under its file).
- **Nesting.** A handler that doesn't push RETI runs with interrupts globally disabled (Blackfin Processor Programming
  Reference rev 2.2, "Non-nested Interrupts", p. 4-60); only crt0.S pushes it, for the main loop at IVG15. So the worst
  case is the main loop + the deepest handler (audio, USB, TWI), with an NMI's on top only while failing. A handler
  that pushes RETI fails the check.
- **Calls through pointers**: a `jim_module` field counts as every module's function in it (from the descriptors);
  the rest are listed by file and name (the `post` callback, the keys' sink, disk mode's and the flash's ops, the
  signals' effects); an unlisted one fails. Recursion fails unless listed with a bound and its reason (the three in
  path.c, the signals' effects). Bricks' stack fallback is listed unreached (the unit always gives audio_scratch).
- `scripts/check.sh` runs it after the Blackfin build (under a second); the margin 400 bytes (docs/drawing.md).

**What it found, and the changes** (worst case: main loop + audio interrupt):

| | main loop | interrupt | free of 4080 |
|---|---|---|---|
| as found (the frames as pushed) | 3892 | 1152 | -964 |
| path.c's `cubic` (9 deep, 88 bytes), `edge` (8, 60) and `run_make` loops over a static list | 2680 | 1152 | 248 |
| Sink's and Hot Tub's `centre[32]` in their state | 2680 | 1024 | 376 |
| `main` in three (start-up, the loop, main), its report and USB logging their own functions | 2588 | 1024 | 468 |

Earlier steps on the way: the settings' pages and the crash report out of `draw_scene` and eight page drawers kept from
being inlined into it (648 to 236 bytes: a module's `draw()` ran under every page's arrays). The path.c loops keep the
recursion's order (the first half, all of it, then the second), so all 63 sessions pass with unchanged goldens; the
deepest path now is a module's knobs drawn through `draw_blocks` with Sink's voices in the interrupt.

**Not done:** the measurement on the unit against the static figure (the plan: the unit's least free must never be
below what the check allows); `jim_os_tick` (256), `draw_blocks` (316), `channel` (304) and `jim_hal_present` (208)
are the next frames to look at; modules from disk need the reserve the plan describes (ADR 0016).


## E201: Cheaper moving frames on FWFFT's and Gears' pages (2026-12-08, framerate lane)

**Why.** The owner's setup (Gears; the drum sampler with drive and FWFFT; tape; master drive, opto and reverb; audio
53-75 %) runs FWFFT's page and Gears' moving at 21 frames a second, 14 at the heaviest load: present about 20 ms,
list about 8 ms and play 11-13 ms wall. E199 made still frames free; this is the moving ones.

**Where the cycles went** (a profile: the page's frame under `bfin-elf-run --trace-insn`, instructions by function,
the list written and the list played apart; simulator cycles from `bench_os_frame`, which now has FWFFT's page with a
chord):

| Page, a moving frame | Cycles (list column) | List written | Played |
|---|---|---|---|
| FWFFT, a chord | 1,825,867 | 767,808 | 1,058,059 |
| Gears, eight keys | 1,748,640 | 811,116 | 937,524 |

- FWFFT's list: **35 % of its instructions in `__udivsi3`**: `visual()` made about 1,000 divisions a frame (each point's
  x twice, each height `v x amplitude / 255`, the ends' easing), about 200 instructions each.
- Both pages' play: the thin strokes' `run_draw` 61-66 % (of it the blend about half), `jim_fill` 15-19 % (about
  1,500 small fills a frame: the solid fills' rows, Gears' walls, the blocks), the list's walk 7-11 %.
- Gears' list: the liner (`liner_to`, `run_make`, `jim_line_to`) about 45 %, its own geometry 8 %.

**1. FWFFT without division a point** (`modules/fwfft/fwfft.c`, `visual()` only; its audio untouched): the points' x
once a frame, stepped by quotient and remainder; a height as `v x (A / 255) + v x (A % 255) / 255`, the last below
65,535 where `(n + (n >> 8) + 1) >> 8` is `n / 255` exactly; the ends' quarters a shift. The same values: every golden
unchanged. FWFFT's frame 1,825,867 -> 1,627,534 cycles (-11 %; the list 767,808 -> 569,476).

**2. The thin strokes' blend and level runs; small fills; the list's walk** (`core/gfx`, every page; pixels identical:
`test_gfx_path`, `test_gfx_blend`, every session's golden):
- `blend()` as `bg + (fg - bg) x al / 32`: one 32-bit multiply, not two (3 cycles each, PRM 4-21). The lanes' borrows
  cancel: checked against the old form for every colour, a seventh of the backgrounds and every alpha (20 G cases, none
  differ). A run's whole-pixel share blends at one alpha worked out once; a run whose whole share rounds to 0 is skipped.
- A level run (slope 0; FWFFT's lines' 80-px flat ends) is blended a row at a time, every middle column at one alpha
  (`run_level`), not a column at a time with each pixel's share worked out again.
- `jim_fill` of one column (Gears' walls under a slanted edge, the blocks' sides): a pixel a row, no row set up.
- `jim_list_play` tests a call's rows first (most calls miss the strip); a clip call's rows are now all of them.

**3. Gears' `animating()` honest** (`modules/gears/gears.c`): true while the driver turned since the last frame
(`idle()` keeps the turn it drew), sparks fly, or a part's name shows or just went; voices on but silent turn nothing,
and the page is no longer written 42 times a second for E199 to find it the same (the list's 8 ms a frame on the unit).
`test_engine_gears`: no audio since the frame, not animating; a block of sound, animating.

**Simulator, after 1-3** (`bench_os_frame`, the list column, cycles a moving frame):

| Page | Before | After | |
|---|---|---|---|
| FWFFT, a chord | 1,825,867 | 1,281,471 | -30 % |
| Gears, eight keys | 1,748,640 | 1,653,168 | -5.5 % |
| Gears' screen, every part (`bench_gears_screen`) | 2,577,826 | 2,419,131 | -6 % |
| The tape, the mixer, the drum synth | 469,444 / 226,163 / 411,400 | 420,770 / 220,214 / 380,642 | |

**4. A still strip of a moving screen isn't played, summed or copied** (general, the display path; `hal_op1.c`,
`jim/gfx.h`): FWFFT's picture moves in strips 0-3 while the blocks under it (strips 3-7) stand still; Gears' turn in
strips 1-4, strip 0 and the bar's strips don't change. E199 only skipped a whole frame. Now each list's calls are
indexed by the 20-row strips they touch (`jim_list_bands_make`, one walk of the list), and a strip is compared with
the shown frame's, call by call in its clip (`jim_list_band_same`; `jim_list_same_rows` is the plain reference; a
band over 400 calls or a list with an image in the strip is never the same). A strip is kept when its calls equal the
shown frame's and the shown frame's equalled the frame before it's (`strip_kept`): with two panel frames the one
drawn into is that frame before, so it holds the strip's pixels already, and its checksums and copied flags stand. A
failed copy, an overflow or the panel's restart clear it. A frame whose every strip is kept is E199's same frame. The
`display: frames` line now says `(same N, strips kept N)`. On the unit the checksums cost about 1.3 ms a frame
(E199's line, 8 strips): a kept strip saves its eighth of that and its play.

`bench_os_frame`'s new column models it with the panel's two frames, each frame shown checked against the scene drawn
whole (**panel pixels differing 0** on every page), and the index's cost. Tests: `test_gfx_path`'s `test_same_rows`
(a stroke moved, its colour, a clip's columns, two changes apart: never "same" where the strip's pixels differ, always
"same" away from the change, the index agreeing with the reference; an image; an overfull band; an overflow).

| Page, a frame played | E199 | E201, strips kept | of it the index and compares | strips kept a frame |
|---|---|---|---|---|
| FWFFT, a chord | 1,271,460 | 1,124,086 | 45,145 | 4 of 8 |
| Gears, eight keys | 1,655,627 | 1,624,441 | 50,468 | 3 of 8 |
| The drum synth, two keys (nothing kept) | 380,726 | 397,451 | 15,394 | 0 |

The simulator has no checksums; on the unit each kept strip also saves about 0.16 ms of them. Where nothing is kept
the index costs 2-5 % of a frame (the index's walk is in L1: 1 KB).

**Results, the simulator** (cycles, a moving frame; `bench_os_frame`):

| Page | Before E201 | After | |
|---|---|---|---|
| FWFFT, a chord | 1,825,867 | 1,124,086 | -38 % |
| Gears, eight keys held | 1,748,640 | 1,624,441 | -7 % |

**On the unit (to measure):** the owner's setup, FWFFT's page with a chord, then Gears with a chord:
`jimos log --target device --for 30` and read `display: frames` (`list`, `play`, `sums`, `strips kept`), `os: frame
wall us mean/max`, `frames a second`, and `stack: least free bytes` (over 400; the static check says 444). Expected:
FWFFT's play about 40 % lower and its sums about 60 % lower, about 4 strips kept a frame; Gears' sums about 35 %
lower, `list` unchanged on a moving frame but no frames at all while its voices are on and silent. The panel must
show no stale strip: watch the blocks under FWFFT while turning its encoders (a turned value redraws its strip), and
Gears' gears for a missing or frozen band.

**Not done:** Gears' list (810 K cycles a moving frame) is spread thin: the thin strokes' liner about 45 %, its walls
and fills about 20 %, its own geometry 10 %; no one change left that is worth its risk. The thin strokes' per-pixel
blend is now one multiply; what remains in the play is per pixel.

## E202: The FFT's stages as Blackfin kernels: FWFFT 190-203 to 157 per mille on the unit (2026-12-08)

**Why.** Under the owner's setup the audio took 53-75% of the CPU and the screen, drawn in what is left, fell to 21
and 14 frames a second (E199's moving frames). FWFFT was nearly half the audio: 200 of 434 per mille, and its two
transforms 105k of the 180k cycles a hop (E195).

**What the compiler made.** `jim_fft`'s butterfly was about 99 cycles (complex 1024: 507,045): four `q31_mul_q31`
(eight instructions each) with eight values live, more than the eight data registers, so each was moved through
P, I and B registers between the multiplies.

**The kernels** (`core/dsp/src/bfin/fft_pass.S`): `jim_fft_stage_half_bfin` and `jim_fft_stage_full_bfin`, one stage
of the forward and of the inverse transform a call, defined by `jim_fft_stage_half_portable` and
`jim_fft_stage_full_portable` (the loops `jim_fft` and `jim_ifft` had, by stage). The same arithmetic in the same
order, so every result is the bits it was: `q31_mul_q31` as fixed.h's (hh and hl in one dual-MAC instruction, lh on
MAC1, the two shifts, the sums), the twiddle read from `jim_fft_cos_table` as `jim_fft_twiddle` reads it (a stage's
angles are under half a turn: two quadrants), the four outputs from two saturating add-and-subtract instructions,
b.im and a.re read in parallel slots, the pointers moved on as soon as read (the stores through I0 and I1: no stall).
Pushes 28 bytes; L registers untouched; both loops run out. A first version, a kernel a twiddle, gained 23%: in the
late stages a call and a twiddle (about 55 cycles) for one butterfly.

**Bit for bit.** `tests/test_fft.c`'s `test_pass_kernels` (Blackfin simulator): every stage of every size 2..1024,
both kernels against their references, on random values at every scale and Q31_MIN, Q31_MAX, 0: none differ. The
transforms' tests against the 64-bit reference and FWFFT's golden (0x2253e539) pass unchanged.

**Cycles** (simulator estimate; the kernels in L1 code, +684 bytes):

| | before | after |
|---|---|---|
| complex fft 1024 | 507,045 | 316,901 |
| complex ifft 1024 | 481,445 | 302,564 |
| real fft 512 | 125,069 | 85,581 |
| FWFFT, defaults, a frame (per mille) | 1,396 (153) | 1,126 (124) |
| FWFFT, everything on | 1,488 (164) | 1,218 (134) |

**On the unit** (run from RAM, the owner's setup, FWFFT on the drum's chain, no notes): `drum/FWFFT 157` per mille
(190 in E197, 200-203 this morning), all 473, 0 late, stack least free 1428. The unit's figure over the simulator's
is 1.27, as it was before the kernels (190 / 153 = 1.24): hand-written, in L1, they ran as the simulator says here.

**Seen again, not from this:** a RAM run whose image took 31 s to send (4-6 s as a rule) never came back on USB, as
one did in E198 (56 s); no crash recorded, the watchdog didn't restart it; power cycled by the owner. The same image
sent in 4.4 s started. Open: what a slow send leaves the hand-over in.

**Not done:** FWFFT's own 75k cycles a hop (the CORDIC, the windows, the bins); the real transform's unpacking is
still C.

## E203: The core idles between interrupts on battery; the gauge found shut down (2026-12-08)

**Idle** (M7 step 5). The main loop polled without stopping. Now, at the end of each pass, the core runs `IDLE`
(PGR rev 2.2 p16-2) until the next interrupt (`idle_pass`, os_main.c):
- **only with the audio interrupt running** (a block every 2.9 ms: nothing is sure to wake the core otherwise) and
  **no USB host** (no start of frame for 20 ms): on USB the unit is powered, and USB's transfers are served by the
  main loop. `jimos-os-idletest` idles with a host too, to be measured over USB.
- **No clock or voltage change:** sleep and deep sleep need PLL_CTL and VR_CTL, not touched.
- **SIC_IWR as SIC_IMASK.** The first build idled 6,000 times a second for under 1 us each: by default every
  peripheral line wakes the core (HRM rev 1.2 p5-6), and the panel's video keeps lines up that nothing serves (the
  data sheet's interrupt table: PPI error 6, DMA0 15, timers 0 and 1 at 32 and 33, the NFC's status 48, seen in
  SIC_ISR at every wake). Only the interrupts JimOS serves may wake it now, written with interrupts off as the manual
  asks (clocks.c writes SIC_IWR for the PLL's IDLE the same way).
- The report's loop line gains "idle per mille", and a line with the IDLEs, their mean and the lines up at waking.

**Result (unit, run from RAM, the owner's setup, the screen still):** `jimos-os-idletest` over USB: idle 296-337 per
mille, 23,000-26,000 IDLEs in 10 s of 128 us each (USB's start of frame, 125 us at high speed, wakes it), audio 0 late,
3,445 blocks every 10 s as before: **the cycle counter runs on in IDLE** (had it stopped, the OS's clock, which is
counted in cycles, would have run slow against the audio's). `jimos-os` with a host: 0 per mille, as designed (18
IDLEs of 1.77 ms at start, before the host's first start of frame: the audio waking it). A RAM run sent to an idling
image: 4.5 s, as usual.

**The battery gauge** reads `status 80 control FF count FFFF` on this unit (E66-E67: control E0, count D63C). Control
bit 0 is the LTC2941's shutdown (data sheet Rev. C, register B): the gauge doesn't count, and the header's "100%" is
the frozen count's. JimOS writes nothing to it (no write entry for 0x64). To rule out the driver, `twi.c`'s reads now
check the receive FIFO holds the bytes (TWI_FIFO_STAT's RCVSTAT, HRM rev 1.2 p23-40; a transfer reported complete with
none would have read 0xFF from the empty FIFO): the bytes were there. So the chip holds 0xFF. The key reads, through
the same check, are unchanged. Restarting it is a write (the stock firmware's 0xE0, E52): the owner's call.

**Not done:** the current saved. The gauge can't measure it while shut down; a USB power meter on a charger (no
host: the normal image idles) against `jimos-os` on a computer's port would. Keys and encoders on battery, by hand.

## E204: A setup restored at start lost modules, "refused: busy, try again", and saved itself without them (2026-12-08)

**Seen.** On the unit at every start, with the owner's setup of the afternoon (gears with FWFFT, opto, moon and drive,
two LFOs; the drum sampler with drive and FWFFT; tape; master drive, opto and reverb): `module: refused: busy, try
again` seven times, then `live: setup restored`. The same on b1986cc (before E201 and E203): not from them.

**Why.** The setup is restored in one main-loop pass (live.c), each module put with its parameters through the queue
to the audio path (64 events; a put needs 4 + JIM_PARAM_COUNT free). The audio path drains it a block at a time, so
within one pass the queue filled and every module after it was refused. A few seconds later the setup settled and
was saved as it then was: **the refused modules dropped out of the saved setup too.** The owner's drum sampler, its
drive and FWFFT, and the master's drive, opto and reverb are gone from it; nothing keeps an older copy.

**Change** (`core/os/src/audio.c`, `room_for`). Where a put, an insert or a move would be refused for the queue, the
main loop waits for the audio path to drain it: bounded by spins (about 25 ms on the unit), not time, since in the
simulator the audio isn't rendered beside the main loop and the queue can't drain while it waits (it gives up there as
before). A burst of puts (a setup at start, a sound loaded) now waits a block or two instead of losing modules.

**Result (unit, RAM run, the saved setup as it now is).** No refusal; `live: setup restored`; everything the file
holds is playing. The bigger setup has to be put back by hand to see it restore whole.

**Also:** `tools/check_stack.py` compares real paths (a checkout under /tmp is /private/tmp's: the compiler's titles
and the checker's root disagreed, and every listed call through a pointer looked unlisted).


## E205: FWFFT's hold, band gates and blur, after Autechre's nineFly (2026-12-08)

**Question.** The owner pointed at the first minute of nineFly (*NTS Session 3*) as "FFT magic". What does its
spectrum show, and can FWFFT do it?

**What its spectrum shows** (the owner's 96 kHz FLAC, ffmpeg's `showspectrumpic`; not listened to). 0-2 kHz at about
2.5 Hz a row: thin, dead-steady sines at unrelated frequencies (about 590, 760, 1020, 1140, 1310 Hz), each 0.2-1 s,
starting and stopping hard: peaks held and let go, each in its own time. Beside them, soft round blobs, 150-200 ms,
stacked in columns: a spectrum blurred in frequency and time. Above 14 kHz, blocks with straight edges at 14.4 and
18 kHz, gated with the beat. The fans near 18 kHz recur at 36 kHz: a ringing tone and its harmonic, not processing.

**Built** (the owner chose to fold the new controls into the like ones). **Hold** (shift + orange, the free slot):
each bin, when its count runs out, takes the level and turn it has now and keeps them for a random 1-2H frames (H 23
ms to 2.1 s on average); its angle turns on as it last did, so a held peak is a steady sine at its true pitch even at
172 Hz a bin. **Gate** two-sided, off in the middle: right as before; left, 8 bands muted on 16ths in a one-bar
pattern each (the transport's 16ths while it plays, else its tempo). **Crush** became **blur/crush**, off in the
middle: right as before; left, the levels blurred across the bins (a one-pole up and one down). Each right half is
the old control over its whole travel: the golden's events moved there (20000 to 26384, 9000 to 20884) and its hash
is unchanged.

**The blur needed noise.** Blurring the levels alone spread nothing: a vocoder's bins near a tone all turn at its
rate, so they all play the tone (3 bins away: -173.6 dB sharp, -180.6 blurred). The level a bin gains from the blur
now goes out at a random angle each frame: -48.6 dB there, 125 dB up (`test_blur_spreads`).

**Seen** (the simulator, a chord through FWFFT, `jimos record`, its spectrogram). Hold with the gate's peaks: steady
lines starting and stopping each in its own time; bands: sharp dark gaps on the 16ths, different per band; blur:
peaks filled out into noisy patches. Held bins of one partial can beat against each other (a fine ripple on a line)
when the sound moves: they took their angles at different times.

**Cycles** (simulator estimate, `bench_effect`, a frame):

| FWFFT | before | after |
|---|---|---|
| defaults | 1,126.2 | 1,130.3 |
| shift, gate, whisper, scramble, crush | 1,218.2 | 1,207.8 |
| hold, bands, blur | | 1,257.1 |

The first try cost the defaults 1,188.8 (+5.6 %) with every new control off: a branch for the hold in the levels'
loop (22 cycles a frame), and the output loop's two copies inlined side by side (13: the compiler did less for both).
The hold is now a pass of its own, the bands too, and the output loop's copy with the hold's and the blur's work is
out of line. Bulk 10.8 to 12.6 KB (the holds, the levels before the blur).

**Saved setups:** a parameter's value is kept as it is, so an FWFFT saved before this with gate or crush at 0 (off
then) comes back with nearly every band muted or the widest blur: turn them to the middle. Values aren't versioned
in the module ABI; a migration would need a hook there.

**Not done:** on the unit (FWFFT's per mille there; E202 measured 157 at defaults).

## E206: 0.1.2, run from RAM on the unit (2026-12-08)

`JIM012.OP1` (handed over as `JIMOS-0.1.2.OP1`; package sha256 0869edc8…, 329,668 bytes; gate passed), from 9208f89
plus the version: E198-E205 since 0.1.1 (the jacks and the speaker through the core's signals, ADR 0017; the stack's
worst case checked and 440 bytes under the margin; a still screen and still strips not drawn again; cheaper moving
frames; the FFT's stages as kernels; idle on battery; the restore waiting for the queue instead of losing modules;
FWFFT's hold, band gates and blur). `check.sh --device` and 63 sessions passed.

**Run from RAM** over the owner's saved setup (as E204 left it): "JimOS 0.1.2 started", the store mounted (884 ms),
"live: setup restored" with no refusal, 0 late, stack least free 1440. The two "less big memory than it asked"
warnings are the tape's and the recorder's, as since E197. The safety nets and `--full` were not run: nothing in
crt0, op1.ld, the crash and watchdog code or the cache set-up changed (main split into start and run in os_main.c;
the IDLE leaves the clocks alone).

## E207: The gauge restarted; idle saves about 5 mA of 78 (2026-12-08)

**The gauge.** The owner approved the stock firmware's control write (E52: 0xE0 at every start): one allowlist entry,
`0x64 0x01 0xE0`, and `gauge.c` writes it once a start when control reads otherwise. On the unit: "control FF: 0xE0
written", then `control E0`, the count falling on battery and rising on USB. The percentage counts from 0xFFFF as
full, so it is right from the next full charge.

**The measurement.** `jimos-os-idleab` (run from RAM): idle in even 2-minute windows only, the count read fresh at
each window's start. The owner's rebuilt setup, a still page, 12 minutes on battery, USB out. A count is 0.010625 mAh
(prescaler 16, the sense resistor taken as 50 mOhm, E83: the ratio below doesn't depend on it).

| Window | Idle | Idle per mille | Counts in 120 s | Current |
|---|---|---|---|---|
| 4 | on | 776-781 | 228 | 72.7 mA |
| 5 | off | 0 | 247 | 78.7 mA |
| 6 | on | 700-703 | 233 | 74.3 mA |
| 7 | off | 0 | 246 | 78.4 mA |

**Idle saves 5.0 mA, 6.4%** (73.5 against 78.6), with the core idle 70-78% of the time (IDLEs of 1.2-1.3 ms, the
audio waking it). At 1,800 mAh: about 22.9 h without, 24.5 h with. Small for that much idle time: plain IDLE stops
the core's execution, not its clock, and the rest of the unit (the panel, the codec, SDRAM) draws the same. More
needs the clock or the voltage lowered while idle (PLL_CTL, VR_CTL: not touched; evidence and the owner's approval).

## E208: The FM radio identified: an Si47xx receiver at 0x11 (static reading of TE-BOOT) (2026-12-08)

**Where.** The radio is tested by TE-BOOT's own function test ("Test %d. FM radio test...", "Set frequency 88.1
MHz.", "FM radio twi timeout - flex not connected?", "FM radio frequency tune failed - missing crystal?"; the stock
application's `fm_radio.cpp:102 ((freq>=6400) && (freq<=10800))`: 64-108 MHz in 10 kHz units). Read statically in
`local/firmware-analysis/disasm_boot_sdram.txt`, nothing copied:
- **The test** (0x1E52): the routine at 0x193E returns 0 (OK), 1 (the I2C timeout) or 2 (the tune failed).
- **The bus:** its transfer routine (0x15FC) calls TE-BOOT's I2C function with **device 0x11**; a wait (0x15CE) polls
  a status byte's bit 7 up to 1,000 times (an Si47xx's CTS).
- **The commands** (AN332's numbering): 0x10 GET_REV (and, for firmware "6" "0", property 0xFF00 set to 0), 0x12
  SET_PROPERTY: 0x0001 = 1, 0x1100 FM_DEEMPHASIS = 1 (50 us), 0x1303 FM_SOFT_MUTE_SNR_THRESHOLD = 0, 0x3302 = 0,
  0x1403 FM_SEEK_TUNE_SNR_THRESHOLD = 6, 0x1404 FM_SEEK_TUNE_RSSI_THRESHOLD = 20, 0x4000 RX_VOLUME = 63, 0x1107
  FM_ANTENNA_INPUT = 0; then a tune to 9240 (92.40 MHz) and a poll of up to 1,000 for its completion. RX_VOLUME and
  the seek thresholds exist on the receivers only: not op1emu's guess, the Si4713 transmitter.
- **Its power and reset:** before it, TE-BOOT sets bit 1 of the power manager's register 1 (0x09; a regulator's I2C
  enable, E54) and drives expander 0x27's GP5 (0x0A, OLAT, bit 5) low, then high: **GP5 is the radio's reset**, the
  pin E44 found the stock raising before audio. JimOS already does both (0x09 register 1 = 0xFE, E54; GP5 high, E44):
  under JimOS the radio should be powered and out of reset now.

**Open:**
- the chip's presence on the unit: a status read (address, read, no command byte), which the driver's reads don't do
  (they write a register first: to an Si47xx that is a command byte);
- the bytes exactly as sent, from an emulator trace of TE-BOOT's test. Read statically meanwhile: POWER_UP (0x18BA,
  its three bytes at 0xFF804910) is **01 50 05**: ARG1 0x50, the crystal oscillator on, GPO2 an output, function 0
  (FM receive); ARG2 0x05, **analog audio out** (LOUT, ROUT). GET_REV is the one byte 0x10. Before POWER_UP, GP5 is
  driven low and, after a delay, high (0x3BEC with 0, then 1): the reset;
- where its audio goes: the test checks it apart from the line in and the mic ("crosshearing radio -> line in",
  "micradiogain" in the stock): an analog path into the codec, or the Si4705's digital output.

## E209: The FM receiver answers: status 0x80 (2026-12-08)

**Change** (reads only; SAFETY.md S4's status read, the owner's approval, e6844c5). `jim_op1_twi_status_read`
(twi.c): the device's address with the read bit and 1 or 2 bytes, no register byte; only devices listed with
`JIM_TWI_STATUS_READ` (twi_reads.def: 0x11, 1 byte, E208). The bytes checked in the FIFO as every read (E203). At
start, after the codec's outputs and the amplifier (so after the power manager's register 1 and 0x27's GP5, E54, E44),
`jimos-os` reads the receiver's status once and logs it.

**Result (unit, run from RAM).** `radio: status 0080`: the Si47xx acknowledged its address and returned CTS (bit 7),
the state AN332 gives after reset and before POWER_UP: on the bus, powered, out of reset, in 2-wire mode, ready for a
command. The gate passed (op1emu's dummy at 0x11 answers 0x80 too). Nothing was written to it.

**Next** (writes: the owner's approval asked): TE-BOOT's sequence as E208 read it (POWER_UP 01 50 05, GET_REV, its
properties, a tune), and where its analog output reaches the codec.

## E210: The FM receiver powered up and the band scanned: an Si4704, 7-11 stations, tuned to the strongest (2026-12-08)

**The rules** (the owner's approval of step 2; 229ab9b): SAFETY.md S4's commands, whole byte strings listed exactly
(`JIM_TWI_COMMAND`), only to a device with a status read; status reads up to 16 bytes. **The driver** (twi.c):
`jim_op1_twi_command` sends a listed string, feeding the 2-byte FIFO as it empties (XMTSTAT); the status read takes
each byte as it arrives (RCVSTAT), then awaits the end. **The list** (twi_allowlist.def, twi_reads.def): TE-BOOT's
POWER_UP 01 50 05, GET_REV, its properties and its tune to 92.40 MHz (E208); AN332's GET_INT_STATUS, FM_SEEK_START
up and down (halt at the band's ends) and FM_TUNE_STATUS with INTACK (DS AN332 207003A p20-23); the 9- and 8-byte
status reads for GET_REV and the tune status.

**The test image** `jimos-os-radiotest` (radio.c, a step a main-loop pass; its code and constants in SDRAM, op1.ld):
power up, 600 ms for the crystal (AN332: at least 500), GET_REV, TE-BOOT's properties (0xFF00 only for firmware 6.0,
as TE-BOOT), TE-BOOT's tune, seek down to the band's bottom, seek up to its top logging each station, then seek down
until the strongest's frequency comes again (counting seeks back first landed one station off: a weak station found
one way and not the other).

**Result (unit, run from RAM, twice).**
- `Si4704, firmware 5.0, component 7.0, revision D`: an Si4704 (FM only; no RDS), not the 6.0 TE-BOOT allows for.
- One command answered ERR: 0x3302, AN332's AM soft-mute property, which an FM-only part doesn't have (ignored).
- TE-BOOT's tune: 92.4 MHz, RSSI 30 dBuV, SNR 0.
- The scans: 7 stations (88.1-106.8 MHz), then 11 (90.3-106.8); the strongest both times **90.3 MHz, RSSI 54-56
  dBuV, SNR 24 dB**, tuned. A scan across the band takes about 8 s, the main loop running throughout.

**Not done:** hearing it: its analog output reaches the codec by a path not yet known; de-emphasis is TE-BOOT's
50 us (Europe's), North America's is 75 us; nothing in jimos-os uses the radio yet.

## E211: Where the radio's sound goes: the codec's line input, through a switch on expander 0x20's B0 (static) (2026-12-08)

TE-BOOT's crosstalk tests ("Test %d. No crosshearing radio -> line in" and the rest, L1 code around 0xFFA08338) call
an input selector (0xFFA062A0, its two jump tables at 0xFF803434 and 0xFF803448) with 0 (the mic), 1 and 2, and tune
the radio to 88.10 MHz ("Set frequency 88.1 MHz") with 2 selected. Read statically, nothing copied:

| Selector | 0x20 OLATB B1 | 0x20 OLATB B0 | Codec R4 INSEL (bit 2; its copy at 0xFF906046 + 2 x 4) | Source |
|---|---|---|---|---|
| 0 | 0 | 0 | 1: the mic | the built-in mic |
| 1 | 0 | **1** | 0: the line input | **the line-in jack** |
| 2 | 0 | **0** | 0: the line input | **the radio** |

(0x3826 sets a bit of an expander's register, 0x3874 clears it: expander 0 is 0x20, register 0x15 its OLATB; E208's
reset reads the same way. 0xFFA06192 sets the mask in the codec register's copy and writes it, 0xFFA061C2 clears it.)

**So** the radio and the jack share the codec's line input through an analog switch on 0x20's B0: 0 the radio, 1 the
jack. TE-BOOT leaves B0 at 0 and JimOS never sets it: **JimOS's "line in" (R4 0x010, E81) has always listened to the
radio's output**, silent until the radio was powered up (E210); E81 never tested sound through the jack. Hearing the
jack needs B0 at 1: a write to 0x20, a power device (its port B also switches the panel's supply, i2c-bus.md), with
this static reading as its evidence: the owner's approval.

## E212: The inputs as modules: the mic key as the sequencer key, a page for each input, the FM radio tuned (2026-12-08)

**The owner (2026-12-08):** "The microphone key should open up the current input module. And all the input modules
should have a screen now where there's like gain and [monitoring] and a waveform up in the top row. And then the four
boxes below: for FM obviously it'll be tuning and gain and whatever, for line gain, for mic gain. And then the button
should work exactly the sequencer button does where if you click into it, it's monitoring. If you click again, it turns
it off. And then a shift click of the button brings you to the selection." The owner chose real input modules for the
mic, the line in, a computer's sound and the FM radio, hardware reached only through the core, and full tuning
(64.00-108.00 MHz in 10 kHz) with seek; and approved the ABI 7 amendment below.

**ABI 7 amendment** (module.h; ADR 0012's notes). `jim_input_state.route`: the platform's input the input module hears
(`JIM_ROUTE_NONE` 0, the library, which makes its own; `_MIC` 1, `_LINE` 2, `_RADIO` 3, `_USB` 4). `jim_state.radio`
(`freq` in 10 kHz, 0 unknown; `rssi`, `snr`, `busy`), written only by the host. Actions: `SET_ROUTE` (15, refused
outside the routes), `RADIO_TUNE` (16, refused outside 6400-10800) and `RADIO_SEEK` (17, +1 or -1 only): the last two
change no state, the reducer leaves them for the main loop as `SET_SAFE_AREA` does; the host-only `HOST_RADIO` carries
what the receiver reports (`JIM_RADIO_PACK`). `input.source` is the inputs list's row, every row a module:
`JIM_INPUT_MIC/LINE/USB/MODULES` are gone (the samplers ask `route == JIM_ROUTE_NONE`). `JIM_FLAG_INPUT_JACK` (0x400)
marks the line in, so a cable in finds it by role. HAL: `JIM_SOUND_IN_RADIO`, `jim_hal_radio_tune`, `_seek`, `_status`.

**The core.** `use_source(i)`: SET_ROUTE NONE, the catalogue's i-th input module put (its init asks for its route), then
SET_INPUT i; at start the first, the mic. Two signals (ADR 0017): `INPUT_ROUTE`, whose effect selects the platform's
input (NONE selects the mic, so the radio powers down; an input the platform lacks falls back to the first module; the
radio is tuned again where it was), and `RADIO`. A main-loop step hands TUNE and SEEK to the HAL and asks the receiver
after a request and every 100 ms while the route is the radio, posting HOST_RADIO when it changed. The jacks: a cable in
while the route is the mic, the JIM_FLAG_INPUT_JACK module; out while it is the line, the first module.

**The mic key** (as the sequencer key): off, monitoring on and the input's page; on, from another page, its page; on
its page, monitoring off and the page stays (its top row says "off"). Shift + mic: the inputs list (mic, line in, usb
in, fm radio, library); a row chosen is heard and its page opens. The samplers' cases stay: with a platform's input
the sampler takes the mic key (its sampling page); with the library its page; the library's page left for a platform's
input from the list returns to the sampling page once the state shows the new route. Monitoring off no longer closes
the page (`follow_input`); a sample taken into the instrument closes it explicitly.

**The modules** (`modules/input_mic`, `input_line`, `input_usb`, `input_radio`): each passes its input through (silence
with none) and asks for its route at init and when shown. Gain on white on every input page (the radio's blue and green
are its tuning and seek), endless, 1 dB a detent, shown from the state; a turn counts from the module's own last request
until it lands (0.1 s at most; a tune 0.5 s), then from the state again, so quick turns add up and a seek is followed.
The radio: tuning on blue (100 kHz a detent; shift + blue 10 kHz), seek on green (right up, left down), gain on white.
The top row: a scrolling min/max waveform (`jim/dsp/scope.h`, 64 columns of 1024 frames, 1.5 s; `jim_ui_scope` takes
plain peaks) in white, the gain's colour, "monitoring" or "off", the gain, and for the radio the signal (RSSI and SNR)
or "seeking"; animating only while the scope holds sound.

**The unit** (hal_op1.c, over E213's service): the radio selects the codec's line input, the line's source the radio
(B0 0) and powers the receiver up; the line the codec's line input, the jack (B0 1), the receiver down; the mic and USB
as before, the receiver down.

**Cost** (bench_effect, simulator cycles, compiled code; on the unit modules run from SDRAM through the instruction
cache, E109): an input module, the pass-through and the scope fed, 35.5 cycles a frame, 0.3 % of the processor. The
scope's peak was first written with an abs of a 16-bit value, which the Blackfin build gave as 32767 for -32768 (the
simulator's test_scope caught it): it is max(-lo, hi) now, lo never above hi.

**The simulator:** pretend stations at 88.1, 90.3, 93.7, 97.7, 101.6 and 106.8 MHz (a tune lands at once, signal 45
on a station and 8 off one; a seek is busy 300 ms, then the next station that way); a `radio` command logs the status;
every input selects. Sessions: inputs.jss (the mic key, the list, gain, the waveform; golden/inputs-*.png) and
radio.jss (tuning, fine tuning, seeking, the band's ends; golden/radio-*.png), each golden looked at; m5_pages,
library, library_preview, sampler_input, jacks, tape_features and stack updated (the samplers' and drum sampler's
goldens: the bottom bar names the module, "mic" for "mic in"; m5-inputs five rows; stack-all four more modules).

**To check on the unit:** the mic's page and its waveform with the mic (monitoring on and off with the mic key);
shift + mic, the line in with a cable in the jack (heard through the jack, B0 1); the fm radio chosen: the receiver
powered up ("powered up" in the log), tuned where it was, blue and shift + blue tuning, green seeking, the signal in
the top row, and heard; back to the mic: the receiver powered down. The jimos-os-radiotest image's start hook powers
the receiver up, but the mic's route now selects the mic a pass later, which powers it down again.

**Result (unit, jimos-os at 0423490, run from RAM, 2026-12-08).** A cable was in the input jack, so the setup came
back on the line in ("the line's source: the jack"). Shift + mic listed five inputs, line in in use. Choosing fm
radio: "input: fm radio", "the line's source: the radio", "power up", the one ERR E210 saw (0x3302, an AM property,
ignored), "tuned: 88.1 MHz, RSSI 53 dBuV, SNR 8 dB"; the page as the golden, signal and snr following. Green right
one detent: "tuned: 90.3 MHz, RSSI 47, SNR 26"; blue +3: 90.6 MHz, -3 back to 90.3. The mic key on the page: "input
off" (the top row "off"), again "input on". The module costs 5-6 per mille (the cpu line). **Not yet heard:** on 90.3
with SNR 29 the input's peak (E80's "in") stayed 0x0026, about -59 dBFS, and 0x0095 with the gain at +12 dB: next to
nothing reaches the codec from the receiver. Open: whether the jack's cable breaks the radio's path (a switched jack)
with B0 at 0, the receiver's analog output (POWER_UP's OPMODE 0x05, RX_VOLUME 63 set), or the codec's line gain;
next, the same with no cable in the jack, and the owner listening.

## E213: The radio as a service; full tuning; the line's source switched (platform side) (2026-12-08)

**The rules** (the owner's approvals, 084d1d3): S4's ranged command, so FM_TUNE_FREQ takes any frequency of
64.00-108.00 MHz (`JIM_TWI_COMMAND_RANGE`, the field at bytes 2-3; the driver checks the range); and `0x20 0x15 0x29`
approved: OLATB with B0 high, the panel's supply bits as they run.

**radio.c** becomes a service the main loop steps in every image: on (POWER_UP, 600 ms for the crystal, GET_REV,
TE-BOOT's properties but its 50 us de-emphasis: AN332's default, 75 us, is North America's, the owner's), a tune or a
seek at a time, FM_RSQ_STATUS every half second while tuned (the signal), POWER_DOWN when off. New entries: the ranged
tune, POWER_DOWN (DS AN332 p17), FM_RSQ_STATUS (p24). **`jim_op1_line_source`** (hal_op1.c) switches the codec's line
input: reads OLATA/B (an E3 pair), writes 0x29 (the jack) or 0x28 (the radio) only from 0x28 or 0x29.

**Result (unit, jimos-os-radiotest, run from RAM).** "the line's source: the jack", then "the radio": both writes
acknowledged, the panel on throughout. The radio: powered up, tuned to 90.3 MHz, RSSI 61 dBuV, SNR 25 dB.

**Not done here:** the HAL's radio calls and the routes (the input modules, E212, built beside it); hearing it.

## E214: Every module a package: module.json, its tests in its folder, `jimos module` (2026-12-08)

**The owner (2026-12-08):** "Make every module have a manifest json, and conform to the new ABI", and "Existing
modules should be ... a folder per module. They should be packaged up and tested like we expect module developers to
do it." ADR 0016's sections 1 and 5 (up to the `.jmod`, M4.5's) and its consequences; the layout is
[docs/modules.md](../modules.md).

**ABI.** All 36 descriptors were already ABI 7 (`.abi_version = JIM_MODULE_ABI_VERSION`); `jimos-module-info` confirms
it from the compiled descriptors, and the check fails on a descriptor built for another ABI than the core's. No ABI
change.

**Manifests.** A `module.json` in each of the 36 folders: schema 1; id, kind, name and abi as the descriptor's;
version 1.0.0, but 0.1.0 for the four the docs call prototypes (belt, toad, collage, fabric); a description of at most
160 characters from each module's header; MIT; "JimOS contributors". `bulk_min` only for the tape, the ADR's own
example: 10 MiB (about 2 minutes of mono audio of its 40 MiB pool, about 7.9; its init divides whatever it gets, and
its test runs on a small pool). The others leave it out (all or nothing) until their authors decide a floor.

**The check.** `tools/module_info/` builds `jimos-module-info` on the host, linking every folder's library (the table
generated by CMake from `modules/*/CMakeLists.txt`) and printing each descriptor as JSON: no C parsed.
`tools/check_modules.py` checks every folder's manifest (fields, types, semver, kind, name length, description length,
SPDX licence, authors, unknown fields, `bulk_min` within `bulk_size`, unique ids) and the four shared fields against the
descriptor, naming the file and the field; a folder without a manifest or without a descriptor fails. `--self-test`
feeds it 19 broken manifests. In `scripts/check.sh` after the host tests: 0.05 s for both (the host program is built
with the rest).

**Tests in the folders.** The 30 tests of one module moved, unchanged, from `tests/` to `modules/<dir>/tests/` (git
renames; every hash and golden as it was), each added by its folder's `CMakeLists.txt` with `jim_module_test`
(`cmake/jim_module.cmake`: it records the test; `tests/CMakeLists.txt` makes it after the platform's helpers, so host
and Blackfin builds are as before, Blackfin shards included, now given beside the test). Each carries the label
`module:<dir>`; the tests of several modules stay in `tests/` with a label for each (`test_inputs`: the four inputs;
`test_drum_env`; `test_time_screens`). `ctest --preset host`: 128 tests, all passing, the same set as before.
`tools/check_layers.py` treats `modules/<dir>/tests/` as it does `tests/` (host and simulator code), and takes paths to
check one folder. Without tests of their own: safearea and stack (their sessions in `tests/ui/`).

**The verbs** (`tools/jimos_module.py`, reached from `tools/jimos.py`): `jimos module list [--json]`, `info DIR|ID
[--json]` (the manifest, the computed fields, its tests, any problem), `test DIR [--device]` (builds the module's
library and exactly its tests, runs `ctest -L ^module:<dir>$` on the host, and in the Blackfin simulator with
`--device`), `check DIR [--device]` (manifest against descriptor, layering, tests) and `build DIR` (the library for
both targets, check, `check_stack.py` over the image it is built into, then `build/modules/<id>-<version>.manifest.json`
and `.descriptor.json`, then `tools/mkjmod.py build DIR --manifest M --descriptor D --out build/modules/<id>-<version>.jmod`
when that file exists: the loader lane's). Other verbs fall through to `tools/jimos_module_loader.py` (push, install,
remove: the loader lane's). `jimos module build drive`: 2.6 s with the builds current.

**Checks.** `scripts/check.sh` and `scripts/check.sh --device` passed (every Blackfin test ran: the moved tests are new
programs to the record); `./jimos test`: 65 of 65 sessions.

## E215: The module file and its linker: a loaded chef equals the built-in one, bit for bit and cycle for cycle (simulator) (2026-12-08)

**Question.** Can a module be built into a file, then loaded and linked at run time, and run as fast as when it is
linked into the image? ADR 0018, sections 1–3.

**Done.**
- `tools/mkjmod.py` builds `org.jimos.chef.jmod`:
  - 10990 bytes: code 7860, rodata 1264;
  - 123 relocations, 13 imports, against `core/os/exports.def` (124 names, `tools/gen_exports.py`).
- mkjmod checks its own linking at 0x200000 against GNU ld's final link (imports `--defsym`'d): byte for byte equal.
- The stack per field is computed through `tools/check_stack.py` over the image's call graph: init 52, process 112,
  visual 1016, show 124.
- A file is refused if any field goes over `JIM_MODFILE_STACKS`, the built-in modules' maxima. The checker counts one
  pseudo-node per field, so the image's worst case covers any file it accepts. It is unchanged: 3624 of 4080, 456
  free.

**Result.** `tests/test_modfile.c` in the Blackfin simulator ran the loaded chef beside `jim_engine_chef` for 400
blocks:
- the same hash;
- 63819 cycles a block loaded against 63814 built in, +0.008 %.

Simulator cycles are an instruction count, with no cache model.

## E216: Module files while the OS runs: replaced in place, unloaded, the modules folder; the simulator's host libraries (2026-12-08)

**Done.** `core/os/src/modules.c` (ADR 0018, section 4):
- A module of the same id is replaced at a block boundary:
  - a place whose state has the same shape is retargeted (`CMD_RETARGET`), keeping its state;
  - other places are put again with their values and saved state.
- A replaced block is freed once the audio path has let go of it (`jim_audio_reached`) and 3 frames have been drawn.
- The modules folder `modules/<kind>/*.jmod` is read 8 KB a pass, at start and whenever the storage's `changes`
  moves. A file that is refused is remembered by path and CRC.
- The saved setup waits for the first scan.
- Missing modules are said with their id (sound.c, live.c).
- In the simulator, each module builds as a host library (`modules/NAME.so`, `-undefined dynamic_lookup`, with
  jimos-sim exporting the whole DSP library, the UI kit and drawing). The simulator adds `module load NAME|PATH`,
  `module unload ID` and `--modules DIR` (watched; `jimos sim` watches `build/host/sim-modules` by default).

**Results.**
- `tests/ui/module_file.jss`: chef's library replaces the built-in chef on its page with its values kept, plays,
  reloads, unloads, and the built-in chef comes back. The golden was looked at.
- `tests/ui/module_folder.jss`: a file that isn't a module is refused in the log and in the bottom bar, and isn't
  tried again; a stray file is ignored.
- `jimos module push chef --target sim` into a running simulator: `replaced org.jimos.chef (sim)` at its next frame.

## E217: chef dropped from the image; module code in SDRAM within a CALL of L1 (2026-12-08)

**Done.**
- jimos-os no longer links chef. `jimos-os-chefin` keeps it built in, for the measurement in E219.
- Module files' code goes from `___text_sdram_end` (0x000b3f20) to `___sdram_code_end` (0x00100000): 304 KB.
  - The reach to L1 (0xFFA00000) is about 7 MB, wrapping, so it is inside CALL's ±16 MB (pcrel25m2, PRM rev 2.2
    p. 7-8).
  - The data page is write-through (cache.c), so after the copy only the instruction cache needs telling:
    `jim_op1_icache_written` does SSYNC, then IFLUSH a line at a time (PRM rev 2.2 p. 6-20: the instruction cache
    holds no dirty data; p. 17-9), then CSYNC.
- modules.c and modfile.c, with their code and constants, are in SDRAM (op1.ld). L1 bank B has 320 bytes free, L1 code
  7704.

## E218: `jimos module push` on the unit: request 15, a missing module, replace in place (2026-12-08)

**Done.**
- Request 15 (SAFETY.md S5's "a module to load into RAM", in its own commit). The file is staged with request 4's
  chunks; request 15 carries its length and CRC-32; the main loop loads it at its next pass. Request 15 IN returns
  what it did.
- `tools/jimos_module_loader.py`: push, install, remove, list `--target device`, info.

**Results on the unit** (jimos-os run from RAM):
- The saved setup named chef, which isn't in the image: `module: an effect isn't installed (org.jimos.chef): left
  out`; the setup was otherwise restored.
- `jimos module push build/bfin-sim/jmod/org.jimos.chef.jmod`: 10990 bytes in 0.4 s; the unit said `loaded
  org.jimos.chef (usb)`.
- chef appeared at the end of the effects list. Added to the synth chain, its page drew.
- Pushing it again while it played: `replaced org.jimos.chef (usb)`. The page and values stayed, and the audio was
  never late (`late 0`).

**Not tested on the unit:**
- `jimos module install` and `remove`. They write the unit's drive, and agents copy a module to the unit's disk only
  when the owner asks (AGENTS.md).
- So the drive's modules folder on the unit (load at start, after disk mode's eject) is tested only in the simulator
  (E216).

## E219: chef loaded against built in, on the unit (2026-12-08)

**Setup.** The same saved setup: the synth chain had FWFFT (off), opto, moon, drive and chef, with the other units as
saved. Figures are from the log's 10-second report of each place's share of the audio time over the last second
(`jim_os_cpu`, measured with the cycle counter).

| | chef, per mille | all, per mille | late |
|---|---|---|---|
| jimos-os-chefin (built in), 4 reports | 131 | 644–645 | 0 |
| jimos-os + chef.jmod pushed, 4 reports | 130 | 643–644 | 0 |
| the same, after a second push (replaced in place), 3 reports | 129 | — | 0 |

**Result.** A loaded module costs what a built-in one costs, within the meter's resolution (1 per mille, about 0.8 %
of chef's figure). Both run from SDRAM through the instruction cache (E109). The block holding chef's code and data
is the core's to place: the first push put it at the region's start, and the second, its replacement, after it.

## E220: Loaded modules isolated: user mode, CPLB windows, the core timer's budget (2026-12-08)

**Why.** The owner: "Loaded code needs a safety rule ... make sure that these modules are safe ... I want modules to
be super performant". ADR 0019 (proposed) and SAFETY.md S10 (proposed) say what; this is the mechanism and its test.

**The manuals.** PRM rev 2.2: user mode only with IPEND (bit 4 aside) zero, Table 3-1 p3-2; MMRs fault in user mode,
p3-4; protected instructions, p16-3; RTI clears the highest IPEND bit, p4-50; `RETI = [SP++]` holds interrupts until
the RTI, p4-63; deferred exceptions by RAISE, p4-82; EXCAUSE, Table 4-13 pp4-77 to 4-79; DCPLB_DATA's bits, p6-63;
DCPLB_STATUS and DCPLB_FAULT_ADDR, pp6-67, 6-69 (crash.c read both STATUS registers as the fault addresses: fixed to
0xFFE0000C and 0xFFE0100C); CYCLES writable in user mode, p21-29. HRM rev 1.2 ch. 11: the core timer (TCOUNT written
only while stopped). Anomaly 05000494 (an EXCPT lost to an NMI): the return stub is `EXCPT 15; JUMP` to itself.

**Built.** `isolate_entry.S` (the call, the return stub, the exception's and the timer's ends, IVG15 and IVG14 to
rebuild the levels), `isolate.c` (the arena, windows in DCPLB 12-15, the timer and vectors), `crash_entry.S` (user-mode
exceptions and arena misses sent to the isolated call's end; its save area kept in RETE, not USP, which a module owns),
`cache.c` (no core page user-writable; DCPLB rotation ends at 11), the core's seam `jim/isolate.h` (a module watched,
called, named and unloaded by the main loop). The test image `jimos-os-isolatetest` (`JIM_TEST_ISOLATE`): a gain
module run isolated every audio block beside the same code called directly, an empty one for the call's cost, and five
bad ones.

**Result (the unit, RAM run, 6fff1d8).**
- `bad_mmr` (reads DSPID, 0xFFE05000) from the audio path: "stopped: touched the hardware (FFE05000)" (EXCAUSE 0x23).
- `bad_write` (writes a word of the core's L1 data): "wrote outside its memory (FF800078)"; the word unchanged.
- `bad_spin` from the audio path, budget 0.5 ms: "took too long"; audio late 0.
- `bad_spin_main` from the main loop, budget 100 ms: back after 40 003 224 cycles, its count 2 142 018 turns.
- `bad_clock` (CYCLES + 2^30, then returns): returned 7, CYCLES moved 1284 over the call: repaired, not a fault.
- Each named, the unload hook called, the OS on: audio "late 0" throughout, the screen drawing.
- Costs (cycles, 2 s windows, about 700 blocks each): an empty callback isolated from the audio path 800 min / 810
  mean, after another module (windows put in) 765 / 863, direct 1; from the main loop 666; the gain over 128 frames
  isolated 3430 mean (2550 min), direct 1763 (1501). About 0.07 % of a block a call.

**First run's bugs, fixed.** The trampoline tested TCNTL's value where it meant the levels, so a main-loop call RTI'd
twice and faulted on its own STI in user mode (0x2E at the call's `.Lu_last`); that also left `empty` dead, and the
177 cycles first measured were a dead module's refusal. Write-through windows cost the gain about 2000 cycles a call:
the windows are now write-back.

**Not done.** Services from a module (all are plain calls, run in user mode: only pure ones work); IVHW still restarts
the unit; the loader's use of the seam (`jim_os_module_unload` as the hook, the arena's place); ICPLB narrowing to the
module's own code; a static `.jmod` check; the call's cost down (three events per call).

## E221: Gates: an isolated module draws, the core checks and carries out each call (2026-12-08)

**Question.** Can an isolated module call a service that writes the core's state (a drawing call, the UI kit's
record) without being given that state? ADR 0019, "Gates"; PRM rev 2.2 p4-49 (EXCPT n is a service exception: RETX
the next instruction, so a call can go on after it), Table 4-13 (EXCAUSE n for EXCPT n).

**Done.** A gate is a stub (`isolate_gates.S`, from `core/os/isolated.def`): `R3 = n; EXCPT 14; RTS`. The exception
handler saves the module's registers (R0-R3, P0, the callee-saved ones, RETS, USP, RETX) in the call's frame and ends
the call with status 5 (SERVICE), from the main loop only (from the audio path: a fault, cause 0x0E). The core reads
the gate's ten arguments (R0-R2, seven from the module's stack, which must lie in the call's context page), checks and
copies them by the gate's signature (`gates.c`), carries the call out, and resumes the module at RETX with its
registers, stack and RETS back and the gate's return in R0. Only `draw()` and `visual()` are served (`run_served`): a
gate from any other callback is refused. `jim_path_check` (path.c) checks a module's path words and recomputes its box.

**On the unit (jimos-os-isolatetest).** 100 gates (jim_ui_note) in one main-loop call: all served, 2 367-3 258
cycles a gate over three runs (the same call made directly: 53-55). `bad_gate_audio` (a gate from the audio path):
stopped, cause 0x0E. `bad_gate_mmr` (SWRST's address as the string): refused before the core read it, stopped. The
other bad modules of E220 caught as before; audio late 0 throughout.

**Not done.** The gate's cost down (an exception and a call's way in again: about 2 500 cycles).

## E222: A call's frame off the stack; windows left in; the preempted call's stack given back (2026-12-08)

**Stack.** With the merge onto the loader, the main loop's worst case was 3 372 + 1 064 bytes, over the 4 080. The
call's frame (160 bytes) is now static, one a level (the audio path's in L1 bank A, the main loop's in SDRAM), and the
gates are served by the core after the call stops (`run_served`, only for draw and visual), so the audio path's calls
never reach a drawing call: 2 600 + 1 064, 416 free, as before isolation.

**Windows left in.** After a call its windows stay; they're put back only for a main-loop call the audio path
preempted while it was open. The main loop's empty isolated call: 738 -> 687 cycles. The audio path's test alternates
modules, so its figure stays (729-976 min across images and runs).

**A bug the unit found.** Chef isolated stopped 0.3-30 s after it was added, "read outside its memory (03C00FE4)", the
second time `[8000 03C01000]`: a main-loop call (IPEND 0x8000, the main context page) touching the audio page, at
`jim_curve_to`'s `RETS = [SP++]`. USP is one register: an audio-path call preempting chef's `visual()` set it to the
audio page's stack and never put it back, so the main-loop call went on with the audio path's stack. `jim_op1_ucall`
now keeps USP at the call (frame word 160) and restores it on the way out. A dead module's description now says the
levels it was called from and its context page. `stack_main` in jimos-os-isolatetest (80 ms of work on its own stack,
the audio path's isolated calls preempting it throughout) returns the right sum; chef isolated drew for minutes after.

## E223: Privileges: manifest asks, owner grants (2026-12-08)

**Done.** ADR 0019 option B (the owner, 2026-12-08). Grants in `system/privileged` (privilege.c), a module's id and
its file's CRC-32; the loader links an isolated module against the isolated table (gates, substitutes, denied names
refused at load with the name), opens its isolation, and asks on screen when its manifest asked (requests word, header
bytes 120-123: the merge moved it off bytes 46-47, now the machine). The seeder grants the default set. CLI:
`jimos module install --privileged | grant | revoke | list | info --target device`.

**On the unit (jimos-os, RAM run, 36 modules seeded):** every seeded module "loaded (disk), privileged"; cpu line as
before (all 58 per mille idle). `revoke org.jimos.chef`: "replaced org.jimos.chef (disk), isolated" at once;
`grant`: "replaced ..., privileged". `remove` then `install` (no flag): loaded isolated, `list` "isolated", `info
--target device` "not granted: isolated"; `remove`, `install --privileged`: loaded privileged at once. A chef built
with `"privileged": true`, pushed: "asks for privileges: the owner is asked on screen", the pop-up shown, a blue click:
"stays isolated (the owner said no)". In the simulator: tests/ui/privileges.jss (blue, no answer in 30 s, orange).
Afterwards the unit's modules/ and system/ folders were emptied (the owner's next image starts with none).

## E224: Chef isolated against privileged, on the unit (2026-12-08)

**Setup.** jimos-os (RAM run), gears with chef after it on the synth, a C-E-G chord held, chef's page on screen.
Figures from the log's 10-second reports (`jim_os_cpu`; display: frames, draw mean).

| chef | chef, per mille | all, per mille | frames in 10 s | draw mean | late |
|---|---|---|---|---|---|
| isolated (revoked), 4 reports | 136 | 259 | 422-423 | 5.02 ms (list 3.34) | 0 |
| privileged (granted), 3 reports | 136 | 255 | 422-423 | 4.66 ms (list 2.95) | 0 |
| privileged, the first run (built-in figure, E219's setup differs) | 135 | 258 | | | 0 |

**Result.** Chef's audio costs the same isolated (under the meter's 1 per mille, 1 160 cycles a block: its process is
one call a block, about 1 000 cycles in and out). Its page costs 0.36 ms more a frame (its strokes are gates) and
the panel keeps its 42 frames a second. (gears read 64-68 per mille in both: its share moves with the chord's voices.)

## E225: The default set as a payload in the image; no module linked in (2026-12-08)

**Done** (ADR 0018, rewritten).
- `JIM_OS_IMAGE_LIBS` is the core and its export table: no module is linked into any jimos-os image.
- `tools/mkjmod.py` now builds every module of the tree. Five were refused before:
  - the sampler, the library, drumsampler and the tape: their descriptors' macros (`BULK_BYTES`, `TAPE_ENDLESS`)
    were taken for callbacks. Only the function fields are read now.
  - bricks: its `process` was counted at 556 bytes of stack, through `render_on_stack`, which tools/stack_calls.json
    lists as unreached. mkjmod honours that list now, as check_stack does.
- Every module file is built against `jimos-os-empty` (the image with no payload), so the payload never depends on
  itself.
- `tools/mkseed.py` packs the default set (`JIM_DEFAULT_MODULES`: 36 modules) into one payload ("JSED" 1). `seed.S`
  puts it in `.sdram_rodata.seed`; every jimos-os image but `-empty` carries it.

**Sizes** (the linker's map and the LDRs):

| | bytes |
|---|---|
| jimos-os.ldr, every module linked in (b4b9506) | 594,848 |
| jimos-os.ldr, the payload (now) | 711,848 |
| jimos-os-empty.ldr | 280,316 |
| the payload (36 files) | 431,324 |
| the default set's blocks, loaded | 368,212 |
| the module code region (0x6F380 to 1 MB) | 593,024 |

- The default set fits the module code region with 224,812 bytes to spare: the region needn't grow.
- The payload lies at 0x02000000-0x020694DC. `__sdram_used_end` is 0x0213EAC0, under 0x02400000.
- Every image is under the RAM run's 1 MB staging (ramrun.c, E45) and mkpkg's 8 MB.
- The package is still one LDR in TE's container: S2's rules are untouched.

## E226: The seed rules, and the simulator's modules as files (2026-12-08)

**The simulator** links no module either:
- Every module builds as a host library (`jim_sim_<dir>`), wrapped in a machine-1 `.jmod` (`mkjmod.py host`).
- `seed.bin` beside jimos-sim is the simulator's payload. It is seeded into the simulated storage's `modules/` at
  start, under the unit's rules, by the same code (`core/os/src/modules.c`).
- macOS takes about 80 ms to verify a new library at its first `dlopen`. The simulator keeps each library in TMPDIR
  under its content's hash, so a session starts in 0.05 s, not 3 s.
- The storage page's figures and the library's walk leave out `modules/` and `system/`. Every session and golden
  stays as it was.

**`tests/ui/seed_rules.jss`**, with two test payloads (`seed-old`: drive, delay, chef and eq at 1.0.0; `seed-new`:
drive, delay and chef at 1.0.1, eq at 1.0.0, and halo, new):
- The first start writes all four, and the record names them.
- The owner removes delay and replaces chef with another file (chef 2.0.0). Under `seed-new`:
  - delay, removed, isn't written back;
  - chef, replaced, is kept;
  - drive, untouched, goes to 1.0.1;
  - eq, the same version and file, is left alone;
  - halo, never seeded, is written.
- `seed-old` again doesn't take drive back to 1.0.0.
- With the record deleted, only the missing delay is written back; the files already there are kept as the owner's.
- The effects list shows what the folder holds after each step.

## E227: JimOS with no modules (2026-12-08)

**In the simulator** (`tests/ui/no_modules.jss`, `--seed none`; golden `no-modules.png`):
- The start screen comes down on "no modules installed", with how to add some (`copy .jmod files into
  modules/<kind>/`; `in disk mode: shift + help, storage`). The bar reads "synth / no modules".
- Every mode key, the keyboard, the encoders, help, the tape's transport and the inputs list (empty: "no inputs"):
  nothing crashes, and the audio is silent and on time.
- The settings and the storage page work.
- Gears put into the folder plays at once; taken out, it is gone again, and the page says so.

**On the unit** (jimos-os-empty, run from RAM, with an empty modules folder):
- `start screen down at 1800 ms`. The log said each place was left empty, then `no modules installed: add them in
  disk mode (modules/<kind>/) or with jimos module install`.
- The screen showed the same page as the simulator. The mode keys, the keyboard and the encoders were all safe.
- Audio: `late 0`, cpu 11/16 per mille.
- `jimos module install` for gears and the mixer: both loaded at once, and gears played (a peak in the next report).
  `jimos module remove` for both: unloaded, sources none, the bar said "removed: mixer", and the page went back to
  "no modules installed".

## E228: Seeding and boot on the unit (2026-12-08)

**Setup.** jimos-os (the payload) run from RAM. The unit had no `modules/` or `system/` folder. The saved setup was
the owner's heavy one: collage with FWFFT, opto, moon, drive and chef on the synth; drumsynth with drive and FWFFT;
the master with drive, opto and reverb.

**First start:**
- `seed: the image's modules: 36 written, 0 already there, 0 left as you left them`, at 0.706 s. The writes went to
  the storage's queue, in one main-loop pass of 86 ms, before the setup was restored.
- `36 modules loaded from the modules folder (36 linked from the image's copy)`: none read back from the NAND.
- The setup was restored at 0.832 s (0.892 s before). `start screen down at 1801 ms`: the same as with every module
  linked in (1801 ms).

**chef removed** with `jimos rm`: `unloaded org.jimos.chef: its file is gone`, while playing.

**Second start** (the record's key equal to the payload's):
- No seed lines: nothing was looked at.
- `35 modules loaded`: chef, removed, wasn't written back.
- `start screen down at 1802 ms`.

**install, push, remove** (`jimos module`, on chef):
- install: `loaded org.jimos.chef (disk)`.
- push over it: `replaced org.jimos.chef (usb)`.
- remove: the file left the folder; the pushed chef kept playing until the next start, as a push does.

**Not measured:** how long TE-BOOT takes to read the image's 117,000 more bytes from the NAND.

**Afterwards:** every file the tests wrote was removed with `jimos rm`: each module file, the kinds' folders,
`modules/` and `system/` with the record. The unit's files were back to what they were before, except the saved
setup: it was saved while every module was unloaded, so its places are now empty.

## E229: The main loop and audio with every module a file, on the unit (2026-12-08)

**Setup.** The same setup, a c4+e4+g4 chord held for 12 s (`jimos do`), against b4b9506 (every module linked in)
on the same unit. chef was absent in both runs (removed from the folder, as it was absent from b4b9506's image).
The chord spans two 10-second reports in each run, so the two reports are added.

| | linked in (b4b9506) | files (now) |
|---|---|---|
| audio cpu mean, the two reports, per mille | 695 + 731 = 1426, and 693 + 737 = 1430 | 620 + 817 = 1437 |
| audio cpu peak, per mille | 870-880 | 864-870 |
| late | 0 | 0 |
| the places' sum while playing ("all") | 775, 801 | 809, 788 |
| frames drawn over the two reports | 272, 279 | 280 |
| present mean while playing | 26.3 ms | 27.3 ms |
| draw mean while playing | 18.5-19.2 ms | 19.9 ms |
| frame wall | 21 frames a second | 21 frames a second |
| idle, the places' sum | 511-515 | 520 (chef absent) |

- Each place's figure is within 1-2 per mille of its figure linked in (collage 15-16 idle; FWFFT 177-181; reverb
  81-85; the tape 34-35).
- **Result:** within the meters' noise, the audio, the main loop and the screen cost what they did with every
  module linked in. Both runs code from SDRAM through the instruction cache (E109). The display's lateness counter
  read 1 in one window, as b4b9506's read 2 in one of its windows.
- With chef present (the first start), chef took 111-119 per mille, as E219 measured.

## E230: 0.1.3, JimOS with no modules: the release checks, the safety nets and a run from RAM (2026-12-09)

`JIM013.OP1` (handed over as `JIMOS-0.1.3.OP1`; package sha256 80a27ec2…, 175,473 bytes; gate passed), from a911e26
plus the version, built from the `jimos-os-empty` image: no module linked in and no default set to seed (E225), so a
unit starts with whatever its `modules/` folder holds. Since 0.1.2: the inputs as modules (E212), the radio as a
service (E213), every module a package (E214), module files (E215-E219), isolation by default and privileges
(E220-E224, SAFETY.md S10), zero built-in modules and the seeded set (E225-E229).

The release changed the crash path, `op1.ld` and the cache set-up (isolation's CPLB windows), so the milestone checks
ran too (docs/first-flash.md): `check.sh --device --full` passed; the four safety nets from RAM each brought the unit
back into the installed 0.1.2 by itself and were reported by the next start: hangtest ("no clean restart: hung"),
nmitest (two NMIs counted at the 10 s report, the restart reported as a hang, as in every release since E95),
crashtest ("misaligned data access"), stalltest ("the audio stopped for 2 s"). bursttest: all 20 "burst on" lines
`amgctl 01F2`, PPI_STATUS 0x0800 on all; one (14 s) read the display DMA's IRQ_STATUS 0x0009, DMA_RUN with DMA_DONE,
the completion latch (HRM rev 1.2, DMA chapter, DMAx_IRQ_STATUS), not DMA_ERR and no PPI underrun.

**Run from RAM.** The unit's `modules/` still held the 36 seeded files and `system/` its records from E224's test;
they were removed with `jimos rm` so the run starts with none. Then: "JimOS 0.1.3 started", the store mounted (713
ms), each default place "none installed ...: left empty", "no modules installed: add them in disk mode
(modules/<kind>/) or with jimos module install", "live: setup restored", the start screen down at 1800 ms, late 0,
cpu 11/19 per mille, stack least free 2252; the screen "no modules installed". `jimos module install gears
--privileged`: granted, "loaded org.jimos.gears (disk), privileged"; c4 played (peak 0D42xxxx, late 0); `jimos
module remove org.jimos.gears`: unloaded, its grant revoked. The unit is left with no module files (an empty
`modules/synth/`, a grant file with its header only), for the owner's flash.

## E231: 0.1.4, JimOS with no modules and one modules folder; the unit's storage cleared to the factory sounds (2026-12-09)

`JIM014.OP1` (handed over as `JIMOS-0.1.4.OP1`; package sha256 935ee90f…; gate passed), the `jimos-os-empty` image
from 4dcee5c plus the version: since 0.1.3, one modules folder (a `.jmod` dropped into `modules/` loads; the owner:
"you dump modules into the modules folder and it loads it"). `check.sh --device` passed; nothing in crt0, op1.ld,
the crash or watchdog code or the cache set-up changed, so the milestone checks (E230's) weren't run again.

**The unit's storage cleared** (the owner: "delete everything that's not the factory drums and the factory synths"),
with `jimos ls` and `jimos rm` while an image ran from RAM: 229 files and folders removed, then the album recording
and a measurement file the running image had written again. Kept: `content/audio/factory_drum/` (14 files) and
`content/audio/factory_synth/` (9), `/OP1_vdk.ldr` (TE-BOOT's installer's copy: never removed, S3) and
`/cmel_gamma.dat` (this unit's panel gamma calibration, read by TE-BOOT's display driver).

**Run from RAM** on the cleared storage: "JimOS 0.1.4 started", the store mounted (610 ms), "no modules installed:
add them in disk mode (modules/) or with jimos module install", the start screen down at 1800 ms, late 0, cpu 11/16
per mille, stack least free 2352. `jimos module install gears --privileged` wrote `modules/org.jimos.gears.jmod`
and the unit loaded it privileged; `remove` unloaded it and revoked the grant; `modules/` and `system/` were removed
again, so the unit holds only the factory sounds and TE-BOOT's and the panel's files.

## E232: The FM radio heard, on the flashed 0.1.4 with the module pushed (2026-12-09)

0.1.4 installed through TE-BOOT (JIMOS-0.1.4.OP1, sha256 935ee90f…, copied with S5's procedure), so a cold start:
"input plugged" at start, the owner's cable in the line jack, which the guide makes the radio's antenna (OP-1 guide
v2.2, 12.5: "connect a 3.5 mm audio cable (or headphones) to line in and use as an external antenna"). This settles
E212's open question: the cable is not in the radio's way. `jimos module push input_radio` loaded it isolated; the
mixer, pushed, was refused (an isolated module can't be the mixer), so `jimos module install mixer --privileged`.
Shift + mic, fm radio: "audio: input: radio", the receiver powered up, 88.1 MHz; green: 90.3 MHz, RSSI 50, SNR 23;
the input's peak 0x00B2-0x00C6 a 10 s window (about -44 dBFS), and **the owner heard it well** ("No, it's good").
Tuned to 88.1 (CBC Radio One, Vancouver): RSSI 39-43 dBuV, SNR 3-7 with the cable as the antenna. Blue turns of -22,
-12 and -8 detents in one event each tuned at once; one -22 sent while the owner was seeking was lost (not
reproduced: likely dropped while a tune or seek was in flight, radio.c keeps one request; open).

## E233: The module ABI back to 1, the start on tape, no module ids in the OS, a "none installed" page for every key (2026-12-09)

The owner's four decisions of the day, in the simulator (no unit needed).

**The ABI back to 1** ("This is beta internal only software no need for versioning yet. When we hit 1.0.0 we'll
start versioning the ABI"). `JIM_MODULE_ABI_VERSION` 1, every `module.json` `"abi": 1`; the contract is ABI 7's,
unchanged. The rule until 1.0.0 (ADR 0007's amendment, ADR 0016 section 3): a module is built for the JimOS it runs
on. A module file of another number is refused as "built for another JimOS (its module ABI): rebuild it"
(`test_modfile` checks the reason); one importing a name the core doesn't export is refused at link, as before. A
hash of the export table in the `.jmod` header would need a new file format: left for 1.0.0. `module.h` now says
what each field is and does, without "ABI n amendment (date)".

**The start on tape** ("I'd just want to land on tape every time at start up"): `jim_os_start` sets tape mode. 20
sessions relied on starting on the synth page; each now begins with `down synth` / `up synth` (no time passes, so
their timing and goldens stay), and `settings.jss` again after `module probe` (which starts the OS again).
`privileges.jss` waits 100 ms after it so the synth page is drawn under the question: its golden changed only in the
encoder icons' phase.

**No module ids in the OS.** `jim_os_module_defaults` and the id lists in `os_main.c` and the simulator are gone.
Once the first scan is done (before the saved setup comes back), each fixed place takes the first installed module
of its kind in the order read: the tape, the mixer, the synth (the first instrument without `JIM_FLAG_DRUM_ENV`),
the drum (the first with it), the clock, the recorder; the chains start empty (ADR 0018, "The fixed places"). With
the default set this picks what the ids did (gears, drumsynth, tape, mixer, metronome, recorder, the payload being
in `JIM_DEFAULT_MODULES`' order), and all 70 sessions passed unchanged by it. Left: `jimos-os-load`'s fixed worst-case
setup (`diag_load_step`, a diagnostic image, E145) and the simulator's `module gears` and `input library` test
commands still name modules by id.

**"None installed" pages** (the owner: one for every key that opens a module), one helper in `os.c`, each with "copy
.jmod files into modules/" and "in disk mode: shift + help, storage": no mixer (the mixer key's T1 no longer falls
back to the master's effects), no clock (tempo), no inputs (mic), no recorder (COM), no sequencers (seq), no effects
and no modulators (an empty chain with nothing of the kind to add, and its list), and the sequencer, multitrack,
input and recorder lists and the utilities; synth, drum and tape as before, their old per-kind folder hints replaced
by the one modules folder's. The tempo, COM, mic and seq keys open their page with nothing installed instead of doing
nothing. `no_modules.jss` installs only gears and visits each, pressing and turning everything there (the keyboard
still plays); new goldens `no-mixer.png` and `no-effects-installed.png`, `no-modules.png`'s crumbs now "multitrack".

`scripts/check.sh` and `--device` passed; the stack's worst case 3664 of 4080 bytes, 416 free (margin 400).
`test_relocate` failed once in a full `check.sh` (the "state points into itself" scan, for gears, sine and sampler)
and passed in every run after, alone and in `check.sh`: an address-dependent heuristic, not these changes; open.

## E234: Isolated modules draw with the whole UI kit, into a window the core checks (2026-12-09)

The gates (E221-E224) are gone: an isolated module's `draw()` and `visual()` run the UI kit's own code in user mode.
What the kit writes besides the canvas is reached through core-owned pointers (`path.c`'s `wk`, `ui.c`'s `ui`),
pointed for the call into the **draw window** (the arena's MB 1, `jim/gfx_work.h`, `jim/ui_work.h`); the module's
canvas is a list canvas there. DCPLB 13 is the window's whole MB for that call (user-writable), and the same MB without
user writes around it (E236). The list is then copied into the frame's and checked there (`jim_list_join`,
`jim_list_check`), or checked in place and played into a strip. Every export links for an isolated module (no
`isolated.def`). The manual: PRM rev 2.2 p6-53 (page sizes, alignment), p6-63 (CPLB_USER_RD/WR), p3-4 (MMRs in user
mode). path.c's indirection cost draw() 12 and walk() 8 bytes of stack; `sweep()` out of line gives 20 back (opto's
visual 1204 again, within JIM_MODFILE_STACKS); the main loop's worst case 3672 of 4080, 408 free. The kit's and
path.c's initialised data moved to SDRAM (L1 A had 32 bytes too few in jimos-os-isolatetest).

**jimos-os-isolatetest on the unit** (RAM run): every bad module stopped, the sentinel unchanged, the audio on (good
failed 0): bad_mmr (0x23 at FFE05000), bad_write (0x23 at FF80007C), bad_spin (overrun, 0.5 ms), bad_spin_main
(overrun, 40 001 713 cycles), bad_clock (CYCLES moved 2 527), stack_main right. The new drawing ones, each through the
core's `jim_isolated_draw`: **bad_draw_out** (its canvas's list pointed at the core's sentinel, then `jim_fill`: the
kit's own write, made for it in user mode, "wrote outside its memory (FF80007C) at FFA056D2", in L1 list code),
**bad_draw_write** (writes the sentinel while its window is open: FF80007C), **bad_list** (a call of no kind) and
**bad_image_mmr** (an image at SWRST): "drew what the library can't have"; each added 0 calls to the frame, and 0 when
called again (dead); kit_draw after them still drew its 61 calls. Host: `test_isolate` checks clamping, refusals,
the join and the moved working state (same pixels).

## E235: Real memory for isolated modules: two arena pages, bulk as asked, 32 at once (2026-12-09)

The arena is two 4 MB pages: 0x03C00000 and 0x01C00000 (the bulk's top 4 MB: `JIM_OP1_BULK_BYTES` 31 -> 27 MB, the
tape's share 31 -> 27 MB, about 45 -> 39 s of eight tracks; `.slow`, the album and the shared pools unchanged). Homes:
a 4 KB page (255 of them) or a 1 MB page (six); bulk in the smallest page that holds it: 4 KB, 1 MB, or the second
page's 4 MB whole. `JIM_ISOLATED_MAX` 16 -> 32. The miss handler excludes both pages (crash_entry.S). State in L1: not
possible (entry 0 is one locked 4 MB page over both banks and the scratchpad; a window in it overlaps it, and pages
around one would cost about seven of the rotation's ten entries): write-back SDRAM instead. On the unit, the 35-file
default set all isolated (no grants): 22 loaded isolated; refused: five with a home over 4 KB once the six 1 MB pages
were taken (collage, drumsampler, drumsynth, gears, hottub, then sampler: "no room in the isolation arena"), and the
kinds an isolated module can't be. Open: metronome refused, "a choice's name is outside its file" (the descriptor
check; not this change's). Cost of a gain over 128 frames, from the audio path: isolated 1 460-2 950 min, direct
780-880.

## E236: The cache misses of isolated calls, found and mostly fixed (2026-12-09)

`crash_entry.S` now keeps the PCs of the last 16 misses (cache.c's `jim_op1_dcplb_recent`; the 10 s audio line says
the last two). Before: kit_draw (20 fills, texts, strokes; 61 calls) isolated 1 828 DCPLB misses a call, 444 000
cycles against 138 300 direct: the core's work in the window around the call went through entry 12's single 1 KB
page, thrashing between the list's head and its words (`jim_list_append`, `jim_list_check`). Fixes: the window's MB
in entry 13 without user writes around the call (one entry); the list copied first, then checked in core memory
(one read of the window); the call's windows put in before the core writes the exchange (`ops->exchange(domain)`).
After: 0.16 misses a call, **167 500 cycles isolated against 138 700 direct**; an empty drawing call 4 000 cycles. The
FM page (input_radio isolated, its `visual` and `show`) with belt isolated: dmiss **1 300 a 10 s before, 261
after**, 0 with the radio privileged; what's left is an audio call preempting a main-loop call (its exchange through
entry 12: restoring the main loop's windows there would need a hook when a dead module's call is skipped). The FM
page's frame, mean: **577-583 us isolated, 442-448 us privileged**; its audio 13 per mille isolated, 5 privileged.

## E237: `jimos module push --privileged` (2026-12-09)

Request 15's value 0x7E58 loads the staged file as 0x7E57 does, privileged: the owner's grant for this pushed copy
alone (S5's developer command), never stored; privileges_again leaves it be. On the unit: "org.jimos.input.radio:
privileged: the owner's grant for this pushed copy (push --privileged)", "replaced org.jimos.input.radio (usb),
privileged".

**The unit's storage**: jimos-os-isolatetest carries the default set's payload, and its RAM runs wrote it: 35 module
files in `modules/`, `system/seeded`, and `system/privileged` rewritten with their grants. Removed again; the mixer's
file (ABI 7, 0.1.4's) was never touched; `system/privileged` rewritten with the mixer's line alone, from its file's
CRC (`0899280d org.jimos.mixer`; the file before had that line, as far as the record shows). `live/setup` was
written by the runs (the FM radio chosen): it isn't the 0.1.4 one it replaced. Next time: `jimos backup` first, and
jimos-os-empty for runs that don't need the payload.

## E239: The library's surface, designed: 126 exports to 88 (2026-12-09)

The export table (`core/os/exports.def`, what a module file may import) was every name in the published headers. ADR
0020, 2a asks for a designed one. It is now generated by `tools/gen_exports.py` from `core/os/exports.list`, a
reviewed list grouped by header, with a line on what each group gives. `--check` fails on a listed name no header
declares, and on a name a module in the tree imports that the list leaves out. `--internal` lists what a header
declares that the table leaves out.

38 names went, none imported by any module:
- the core's pages and the frame's record: `jim_ui_begin`, `_bar`, `_help`, `_hints`, `_hints_scroll_max`,
  `_columns`, `_block_draw`, `_page_area`, `_animated`, `_logo`, `_logo_part`, `_logo_pieces`, `_count`, `_item_at`,
  `_find`, `_item_visible`, `_key_name`;
- the display list: `jim_list_canvas`, `_play`, `_same`, `_same_rows`, `_bands_make`, `_band_same`;
- the path filler's internals: `jim_path_check`, `jim_path_scratch`;
- the FFT's stage kernels: `jim_fft_stage_{full,half}_{bfin,portable}`;
- the input names: `jim_key_name`, `jim_key_from_name`, `jim_encoder_name`, `jim_encoder_from_name`;
- the groove's resolver, `jim_groove_resolve`, and the voice page's `jim_voice_shown`, `_interp`, `_initial`.

`core/os/isolated.def` lost its 10 lines for removed names (GATE `jim_ui_bar`, `jim_ui_logo`; SUBST
`jim_path_scratch`; DENY `jim_list_play`, `jim_ui_begin`, `_block_draw`, `_columns`, `_help`, `_hints`,
`_logo_part`). All 36 modules still build as `.jmod`.

Left: `jim/ui.h` still declares the core's own page builders. A module calling one fails at link with the name; the
header isn't split yet.

## E240: The log service, ADR 0020's first service (2026-12-09)

`config->log` is a `jim_log_service` with one function, `write(log, level, text)`; `jim_log()` checks for null
(`jim/module.h`). It is given only to a module whose file asks for the capability `log` (Open): `module.json`'s
`"capabilities": ["log"]`, checked by `tools/check_modules.py` and `tools/mkjmod.py` (a name ADR 0020 plans but JimOS
doesn't build yet is refused, saying so), written as bit 8 (`JIM_MODFILE_CAP_LOG`, 0x100) of the header's requests word.
`jim_os_module_capabilities()` reads it back. Without the capability the pointer is null.

The core (`core/os/src/log.c`):
- **The id as prefix.** Each line goes out through `jim_hal_log` with the module's id as its module:
  `info  com.example.hum: hello from hum`. It is cut at 63 characters, and control characters become spaces.
- **Queue-only writes.** `write` only copies the line: into the audio path's queue (8 lines) when called from it
  (`jim_audio_in_path()`), else the main loop's (32). Each queue has a single writer. `jim_log_tick`, in `jim_os_tick`,
  writes the lines out. A full queue loses the line, and the core reports "N module lines from the audio path lost".
  This keeps `jim_hal_log` off the audio path's static call graph. The first version called it and took the deepest
  interrupt from 1064 to 1216 bytes.
- **The rate limit.** A token bucket per module, in milli-lines: `JIM_LOG_BURST` (20) lines full, refilled at
  `JIM_LOG_RATE` (10) a second. A line over it is dropped at drain time and counted. The next line let through is
  preceded by "N lines suppressed (over its rate)", and a count still pending is reported once the bucket allows.
  There are 48 entries, one per id: each module's bucket survives a reload.
- **Placement.** The code and constants are in SDRAM (`op1.ld`). The state is in `.sdram`, zeroed, with no
  initialisers: it first cost 430 bytes of L1 code, then overflowed the isolation test image's bank A by 32 bytes.

**Isolated** (`core/os/src/isolate.c`, minimal edits, told to the isolation lane):
- The exchange's `post_queue` gains `lines` and `line[2]` (a level and 64 bytes).
- `iso_log` (user mode) copies into it. `jim_isolate_config` swaps a non-null `config->log` for `iso_log_service`.
- `end()` hands the lines to `jim_log_from(who, ...)`, forcing a terminating 0.
- `who_now` (saved and restored in `begin()`/`end()` through `was_who`) names the caller.
- Two lines a call; a third is refused (-1).

`core/os/src/modules.c` keeps each loaded module's capabilities, and those of the one being entered, so the config
`enter()` makes already has them. `tests/test_log_service.c` covers:
- the prefix, cutting and cleaning;
- the bucket and the suppressed count;
- both queues' loss reports;
- a module without the capability.

`scripts/check.sh --device` passed. The stack's worst case is 3668 of 4080 bytes, 412 free (margin 400).

## E241: The module SDK, a module built outside the tree (2026-12-09)

`jimos sdk export DIR` (`tools/jimos_sdk.py`; `build/sdk` by default) writes:
- `include/jim/`: `module.h`, `dsp/*.h`, `gfx.h`, `path.h`, `ui.h`, `input.h`, and no core header;
- `lib/`:
  - `exports.def` and `exports.list`;
  - `stacks.json`: each export's deepest stack in this image, `JIM_MODFILE_STACKS`, and the services' pointer calls
    by name;
- `host/lib/`: the DSP, drawing, UI and HAL libraries built for this computer;
- `test/support/`;
- `tools/`: mkjmod, check_stack, check_modules, and `jimos_module_sdk.py`;
- `bin/jimos-module`;
- `sdk.json`: the commit, the ABI, the toolchain's location, the host compiler, the simulator.

`jimos-module build DIR` compiles every `DIR/*.c` with the Blackfin toolchain and the tree's flags. `mkjmod` archives
the objects, links them against `lib/exports.def` alone, and checks for exports only, no register access, and the
stack. The stack check uses the compiler's `.ci` files and `lib/stacks.json`, without the image. It writes
`ID-VERSION.jmod`, and `ID-VERSION.sim.jmod` for the simulator (a host library in the same header).

**The proof.** Every one of the 36 folders in `modules/` was copied to `/tmp` and built with the SDK alone:
- 30 are byte-identical to the tree's `.jmod`.
- eq, fabric, mixer, sink and toad have the same size and stacks, but are linked in another source order.
- tape is larger: the tree compiles it `-Os`, and the SDK doesn't have per-module flags yet.
- bricks needs a `stack_calls.json` in its folder for its "unreached" entry.

drive, built in `/tmp/jimos-ext/drive`, was identical: 1752 bytes; stack init 4, handle_event 0, process 100.

The module's own host tests run from its folder when they need only the SDK's libraries: `jimos-module test DIR`
does this, and so do the scaffold's tests. drive's tests can't: they render through gears, the runtime and the
scenarios.

`scripts/check.sh` runs `jimos sdk check` (the SDK current, then a scaffolded synth and effect built for the unit in
a temporary folder). The ctest `test_module_scaffold` does the simulator's half: a host-only SDK, `new`, `test`,
`push`, and a `jimos-sim` session.

## E242: The scaffold and an outside module, played in the simulator (2026-12-09)

`jimos module new NAME [--kind synth|effect] [DIR]` (`jimos-module new` in the SDK) writes a module that builds,
tests and plays:
- **The synth** is a polyBLEP saw, an SVF lowpass, and an ADSR every 32 frames. Its parameters are cutoff, resonance,
  release and level. `visual` draws saw teeth, softened as the cutoff falls. `show` gives the cutoff as a note name.
- **The effect** has tone (fully open at its top), mix, and level (unity at half). `visual` draws a level line, and
  `show` gives "x1.0".
- Both log "hello from NAME" (`"capabilities": ["log"]`).
- Their tests cover a note sounding or the input passing, block-size invariance, and silence after the release.

On the unit's toolchain:
- hum is 3.4 KB, with stacks init 100, handle_event 72, process 32, visual 908 and show 104 (limits 136, 276, 400,
  1204, 152).
- fx is about 2.5 KB, with process 92 and visual 888.

In the simulator, the scaffolded synth and effect were pushed into the watched folder:
- both loaded isolated and logged their hello with their id;
- the synth played from the synth list, and the effect was added from the effects list;
- the screenshots show the saw with "CUTOFF F#6", and the level line with "LEVEL X1.0".

drive from `/tmp` went in with `./jimos module push /tmp/jimos-ext/drive --target sim --modules WATCH`. It replaced
the seeded drive, isolated. A session added it to a chain, heard audio, then turned its level (enc4) to 0: silence.

The simulator now loads a host `.jmod` from its watched folder or `module load`, as well as a `.so`. `push --target
sim` writes `ID.jmod`.

The unit wasn't used. A device push of an SDK-built module goes through a checkout's `jimos module push DIR --target
device`, as for the tree's modules.

## E243: The radio service; the FM module on it, the radio out of the module ABI (2026-12-09)

ADR 0020's second service, and the shape the rest follow (`core/os/src/services.c`, `services.h`).

**The table** (`jim/module.h`): `config->radio`, a `jim_radio_service`:
- `state`: a `jim_radio_status` the core keeps current: `freq`, `freq_min`, `freq_max` (10 kHz), `rssi`, `snr`, `busy`.
- `tune(radio, freq)` and `seek(radio, direction)`: 0 asked, -1 refused (outside the band, neither way, the queue full).
  `jim_radio_tune` and `jim_radio_seek` check for null.
- Given only to a module whose file declares `"capabilities": ["radio"]` (bit 9 of the header's requests word,
  `JIM_MODFILE_CAP_RADIO`), and only where the platform has a receiver (`jim_hal_radio_status` answers).

**What left the module ABI:** `JIM_ACTION_RADIO_TUNE` (16), `JIM_ACTION_RADIO_SEEK` (17), `jim_state.radio`,
`jim_radio_state`, `JIM_RADIO_FREQ_MIN`/`MAX` (now `jim/hal.h`'s, the platform's band). `JIM_ACTION_COUNT` is 16.

**How a request travels.** The reducer stays the one place that decides (ADR 0012):
- A request is a host action, `JIM_ACTION_HOST_RADIO_TUNE` or `_SEEK` (`state.h`), which `config.post` never accepts.
- Privileged: the table's function checks the value and posts it (`jim_audio_request`, from the audio path or the main
  loop).
- Isolated: the isolated table's function runs in user mode and writes the action into the call's queue beside its
  posts (`jim_isolate_request`). After the call `end()` hands every action of a host type to `jim_services_request`,
  which posts it only if the module's file declared the capability the request needs. A forged one is dropped.
- The reducer records it for the main loop (as before), `radio_step` (moved from `os.c` to `services.c`) hands it to
  the platform, and asks the receiver how it is: at once, then every 100 ms while the route is the radio.

**The state** is no longer in the reducer: the main loop writes what the receiver reports straight into
`jim_service_radio` and feeds `JIM_SIGNAL_RADIO`, so the page is drawn again when it changes. `JIM_ACTION_HOST_RADIO`
is gone.

**Isolate.c's edits** (told to the isolation lane): `jim_isolate_request` (new, 5 lines), the loop in `end()` routing
host types to the services, one call in `jim_isolate_config` (`jim_services_isolated`).

**Tests:**
- `tests/test_services.c` (services.c alone, the rest stubbed): null without the capability or without a receiver;
  requests checked and posted; an isolated module's requests only in its queue, posted after the call, refused without
  the capability; the state and the signal following the receiver.
- `tests/test_state.c`, `tests/test_inputs.c`: the reducer's host types; the FM module on a test's radio service,
  keeping to a narrower band, still without the service.
- `tests/ui/radio.jss` unchanged and passing (its goldens too). `tests/ui/radio_isolated.jss`: the FM module as an
  ungranted file (`build:jmod/test/input_radio-1.0.1.jmod`, `module load build:PATH` new in the simulator) runs
  isolated, tunes and seeks.
- `tools/stack_calls.json`: `tune` and `seek` under `services`. The worst-case stack is unchanged: 3676 of 4080.

## E244: The power service (2026-12-09)

`config->power`, a `jim_power_service` with only a state (read only): `percent` (0-100, -1 not known yet), `charging`,
`low`, `usb`. Capability `power` (bit 10, `JIM_MODFILE_CAP_POWER`), Open.

- **Kept current** by `services.c`'s `power_step`, every main-loop pass, from the core's existing `JIM_SIGNAL_BATTERY`
  and `JIM_SIGNAL_CHARGING` (os.c feeds them from the platform once a second). What they don't carry is asked of the
  platform once a second: `jim_hal_battery_low()` and the new `jim_hal_usb_power()`.
- **`usb`** is the platform's answer or the charging. On the OP-1 `jim_hal_usb_power` is a computer's starts of frame
  (`jim_op1_usb_sof_count`, any in the last 100 ms): a charger sends none, so a full battery on a charger reads 0. The
  simulator answers -1 (can't tell), so `usb` is its `battery N charging`. Not checked on the unit yet.
- **Change:** `JIM_SIGNAL_POWER` (low | usb << 1), with the battery's and the charging's signals.
- **Null** only on a platform that answers `JIM_HAL_NO_BATTERY` (-2, new in `jim/hal.h`) for the battery's percent. -1
  still means "no estimate yet": the unit answers it until the gauge's first reading, after the modules are put, so
  the table is given and `percent` is -1.
- One table for privileged and isolated modules: there is nothing to ask, and the state is the core's memory, which
  an isolated module can read.

## E245: The time service; the real-time clock through the HAL (2026-12-09)

`config->time`, a `jim_time_service` with only a state: `year`, `month`, `day`, `weekday`, `hour`, `minute`, `second`,
`set`, `day_seconds`, `uptime_s`. Capability `time` (bit 11), Open. Read only; setting the clock is ADR 0020's
`time-set`, later.

**The manual first** (HRM rev 1.2 ch. 14, the real-time clock):
- p14-13, "Setting Time of Day": a read of RTC_STAT is always a coherent 32-bit value, so one read gives days, hours,
  minutes and seconds that agree.
- Figure 14-4, p14-20, and p14-7: RTC_STAT and RTC_PREN are **undefined** when the clock's supply first comes up. So
  "was it ever set" can't be read from the chip. A first version took a day count under 365 as "never set", wrongly
  assuming a reset to 0.

**The HAL:** `int jim_hal_clock(jim_hal_datetime *out)`: the date and the time of day, `set`, or -1 with no clock.
- The OP-1 (`rtc.c`'s `jim_rtc_read`): RTC_STAT read once, its days counted from 2010-01-01 (E84). `set` is a guess,
  said so: the prescaler runs and the year is 2011 to 2099. E82 found this unit's clock years off: set, and wrong.
- The simulator: a pretend clock on the virtual clock, counting from 2010-01-01 00:00:00, never set, until
  `clock YYYY-MM-DD HH:MM:SS`; `clock none` takes it away.

**The core** (`time_step`): reads the clock every 200 ms, works out the weekday (Sakamoto's method) and the seconds
since midnight, and counts the seconds since start from the passes' own clock (which wraps after 49 days; the count
doesn't). `JIM_SIGNAL_TIME` follows the minute, so every page isn't drawn again each second; a page showing seconds
animates. Without a clock the service is still given (every platform counts time): `year` is 0.

**Tearing:** the main loop writes the fields one by one, so `process()` (an interrupt on the unit) could read 13:59
between 12:59 and 13:00. `day_seconds` and `uptime_s` are one word each for it. Documented in `jim/module.h`.

**The states' memory:** the radio's, the power's and the time's are in `.sdram` with no initialisers (L1's bank A
grew 16 bytes with them, by the L1 budget's check); `starting_values()` sets them before the first module is given a
table, which on the unit is before `jim_os_start`.

**`modules/status`** (new, `org.jimos.status`, a utility, not in the default set): one row for each state. It is the
services' example and the unit's check. `tests/ui/status.jss` pushes it as `jimos module push --privileged` would
(`module load build:PATH privileged`, new in the simulator).

**Tests:** `tests/test_services.c` (power: null with no battery, given with one not read yet, the state and signal
following; time: the date, midnight, weekdays over a leap day and the range's ends, never set, no clock, the time
since start over a wrap); `modules/status/tests/test_status.c`; `tests/ui/status.jss`.

## E246: The input service; the input out of the module ABI; the input's level measured (2026-12-09)

`config->input`, a `jim_input_service`: the state `route`, `monitor`, `cable`, `gain_half_db`, `gain_applied`, `peak`;
the requests `set_route`, `set_gain`, `set_monitor`, `take_sample` (helpers `jim_input_route`, `jim_input_gain`,
`jim_input_monitor`, `jim_input_take`). Capability `input` (bit 12, `JIM_MODFILE_CAP_INPUT`), Open. Given on every
platform: the input channel is the core's.

**Out of the module ABI:** `jim_state.input`, `jim_input_state`, and the actions `SET_INPUT` (9), `SET_MONITOR` (10),
`SET_INPUT_GAIN` (11), `TAKE_SAMPLE` (12) and `SET_ROUTE` (15). `SET_GROOVE` is now 9 and `SET_SAFE_AREA` 10
(`JIM_ACTION_COUNT` 11; ABI 1 until JimOS 1.0.0, every module rebuilt). `config.post` takes the transport's actions,
the groove and the safe area, nothing of the input.

**How it is built:**
- The input's state is the core's own (`state.h`'s `jim_input_state`, in `jim_state_work`), `source` (the inputs
  list's row) with it: no module needs that. The reducer's cases are the same, under host actions
  (`JIM_ACTION_HOST_INPUT_SOURCE`, `_ROUTE`, `_GAIN`, `_MONITOR`, `_TAKE`), which `config.post` refuses.
- **The state modules read** (`jim_service_input`) is written by the audio path in `reduce_and_publish`, where the
  shared state is published: in `process()` and `handle_event()` route, monitor and the gains hold still and agree, as
  `config->state` does. The core's own readers (the shell, the signals, the gain's follower) take a consistent copy
  with `jim_audio_input`, under the shared state's serial.
- **Requests:** a privileged module's table posts the host action (`jim_audio_request`); an isolated module's writes
  its call's queue (`jim_isolate_request`), and `jim_services_request` posts it after the call if the file declared
  `input`. The inputs list's row and the gain applied are the core's alone: no capability asks them.
- **The cable** is the main loop's, from `JIM_SIGNAL_JACKS`.
- **Change:** the input's existing signals (monitor, route, gain) cover the state; `JIM_SIGNAL_INPUT_GAIN` now packs
  the gain asked with the gain applied, so a page showing the asked gain is drawn again when the platform gives less
  than was asked twice running. The peak is not signalled (a page showing it animates).

**The level** (new: `peak`, 0-32767). The audio path takes each chunk's peak of the input channel's sound (the
platform's input, or the input module's output: what a sampler hears), the larger channel's, before monitoring, and
holds it: up at once, down by 1/128 a 64-frame chunk, to a third in 0.2 s. No input: it falls to 0.
- **Cost** (`bench_os_audio`, Blackfin simulator cycles, compiled code in L1; a 128-frame block): with no input handed
  over, one channel heard 3162 -> 3298 cycles a block, two 4849 -> 4985: +136 (1.1 a frame: the state published and
  the level's fall, twice a block). With the platform's input handed over (the new third case), 6358: 10.7 cycles a
  frame more, the loop itself (ten instructions a frame: two loads, two magnitudes, two maxima, in a zero-overhead
  loop). 0.12 % of the CPU at 44.1 kHz. Not measured on the unit.
- L1: code +196 bytes (`level_of` out of line, `publish_input`), data +4. The stack's worst case is unchanged (3676
  of 4080): the input's signals moved out of `jim_os_tick`'s frame into their own function, since the worst path runs
  through it and it had grown 4 bytes.

**Modules moved:** `input_mic`, `input_line`, `input_usb`, `input_radio` (route at init and when shown, the gain,
monitoring shown), `library` (`jim_input_take`), `sampler` and `drumsampler` (the route read, the gain asked,
monitoring asked). Each declares `"capabilities": ["input"]` (the radio `["radio", "input"]`). None of the four inputs
keeps `config->state` or `config->post` any more.

**A module not from a file** (a host test's, linked in and given to the core itself) now has every capability:
`jim_os_module_capabilities` answered 0 for it, which gave such a module no service at all. No image has one (ADR
0018); a file still gets only what its header declares.

**Tests:** `tests/test_services.c` (given only with the capability, on every platform; each request checked and
posted as its host action; an isolated module's posted after its call only with the capability; the core's own
actions refused whatever was declared; the cable following the jacks); `tests/test_graph.c` (through the real core:
the gain asked, applied and read back from the service's state, the route and monitoring a chunk later, the host
actions refused by `post`, the level up at once and falling); `tests/test_state.c` and `tests/test_inputs.c` on the
new actions and the service; the library's and the sampler's tests with a service of their own;
`tests/ui/radio_isolated.jss` (an isolated module's gain through the queue, monitoring on its page);
`tests/ui/status.jss` (the status utility's input rows: the route, the gain, a WAV as the platform's input and its
level falling, a cable making the line in the input).

## E247: The output service; the master's level measured; the volume knob read (2026-12-09)

`config->output`, a `jim_output_service` with only a state: `speaker`, `cable`, `usb_input`, `volume`, `load`, `peak`.
Capability `output` (bit 13, `JIM_MODFILE_CAP_OUTPUT`), Open, read only. Switching the speaker or what USB carries is
ADR 0020's `output-set`, later (Asked).

- **Speaker, cable, USB out:** from the core's signals: `JIM_SIGNAL_SPEAKER` (os.c's own decision: off with a cable in
  the output jack), `JIM_SIGNAL_JACKS`, and the new `JIM_SIGNAL_USB_OUT`, which the setting "usb out" feeds.
- **The volume knob:** `jim_hal_volume()` (E245's commit added it), 0-1000 or -1, asked ten times a second, and a
  signal (`JIM_SIGNAL_VOLUME`): a page showing it is drawn again when a hand moves the knob. On the OP-1 it is
  `volume.c`'s `jim_volume_position`: the knob's last reading (the one `jim_volume_poll` already takes for the codec's
  headphone volume, with its 2-count hysteresis), as travel over the measured span. No new chip access: the value was
  already read. The simulator has none until `volume N`. Not checked on the unit yet.
- **The load:** `jim_os_cpu_total()` where the platform has a cycle counter (per mille, the bottom bar's), else -1.
- **The master's level** (`peak`): the same measure as the input's (E246), on what leaves the core at the end of each
  chunk (after the master's effects, the click and the recorder). Measured only once a module has been given the
  service (`jim_audio_meter_output`): the default set has none, so it costs the default set nothing.
  - **Cost** (`bench_os_audio`, Blackfin simulator cycles, compiled code in L1, a 128-frame block, one channel heard):
    not measured 3312 (E246's 3298 + 14: the flag's test, twice a block); measured 4762: 11.3 cycles a frame, 0.12 %
    of the CPU at 44.1 kHz. The bench's modules are linked in, so they hold every capability and its figures now
    include it. Not measured on the unit.
  - L1: code +90 bytes, data +5. The stack's worst case unchanged (3676 of 4080).
- **`modules/status`** now shows every service's state: the time, the time since start, the battery, the input (route,
  gain, heard, cable) and its level, the output (speaker, cable, volume, USB) and its level, the load. Its golden,
  `tests/ui/golden/status.png`, is new: looked at (eight rows, the two level bars, nothing under the bottom bar).

**Tests:** `tests/test_services.c` (given only with the capability, and the meter asked for only then; the state
following the signals; the knob and the load asked ten times a second, the knob signalled and kept to 0-1000, the load
not signalled); `tests/test_graph.c` (the master's level through the real core: the input, heard, reaches it; it falls
to 0); `modules/status/tests/test_status.c`; `tests/ui/status.jss` (the knob, headphones in and out, the input heard
and its level on the master).

**What `transport` will take** (ADR 0020's next, left for its own step):
- A `jim_transport_service`: the state `jim_transport` as it is (the clock's ticks, tempo, rate, grid, armed,
  recording) plus the groove and `changed_by`; the requests tempo, meter, rate, start, stop, arm, record, locate,
  groove. `jim_state` is then only the transport, so the service's state can be the same memory: published once a
  chunk under its serial as now, with `jim_state_read` becoming the service's read for the main loop.
- `config.state` and `config.post` leave the ABI with actions 1-9; the safe area (action 10, one utility's) becomes a
  `screen-set` request. `post`'s `self` (who asked, `changed_by`) has to survive: the tape and the sequencers tell
  their own change from another's by it, so the table a module is given must carry who it was given to (a table a
  module, or the asker passed as the service pointer's owner).
- Every module that reads `config->state` or posts, eight today: the tape, endless, arp, the metronome (the clock),
  delay, lfo and fwfft (tempo-synced), and the safe area utility; their tests, which go through
  `tests/support/state_host.h`; the core's own tests of `post`; docs/modules.md's contract pages and
  docs/plans/core-state.md.
- The isolated path already carries requests (the call's queue); isolated `post` and its `real_post` go away with it.
- The reducer, the action queue and ADR 0012 stay: the service is their face, as the input's is.

## E250: A module file's code checked before it loads, at the build and in the loader (2026-12-09, harden lane)

The owner's step 6: a first line in front of isolation (ADR 0019), never the protection itself. The same check twice:
`tools/mkjmod.py` (`scan_code`, at every build) and the loader (`core/os/src/modfile.c`, `jim_modfile_scan`, the end
of `jim_modfile_check`: every file, privileged or isolated), with the same words for each refusal.

**From the manual** (Blackfin Processor Programming Reference rev 2.2, Appendix C; the pages are in mkjmod.py's and
modfile.c's comments). An instruction is 16 bits when its first word is below 0xC000, else 32; 0xC800-0xCFFF opens a
parallel issue with two 16-bit instructions after it. Checked against the disassembler: 103 078 instructions of
jimos-os.elf, 0 differences, and mkjmod compares its walk with objdump's boundaries at every build
(`boundaries_check`). The code is walked from its start (the file says where code ends and constants begin: header
words 104-116, checked to fit together).

**Refused**, each named with its offset ("its code: RTI at +0x388"):
- RTI, RTX, RTN, RTE; IDLE, CLI, STI, RAISE (protected, Table 3-3 p. 3-4); EXCPT (the call's way back is the core's
  own); CSYNC, SSYNC, EMUEXCPT, ABORT, TESTSET; FLUSH, FLUSHINV, IFLUSH (anomaly 05000443: IFLUSH at a loop's end);
- a move, push or pop of USP, SEQSTAT, SYSCFG, RETI, RETX, RETN, RETE, EMUDAT (register group 7, Table C-4);
- a pointer, index or base register's high half loaded with 0xFFC0 or more and no relocation on it (an MMR's
  address as the compiler makes it);
- a jump, call or loop set-up to anywhere but the start of one of the module's own instructions (a call of a core
  function is the loader's PCREL24 relocation against an import, and nothing else);
- relocations: out of order or out of the file; a kind the loader doesn't know; one that patches anything but the
  field its kind is for (a call's on a CALL or JUMP.L, a half's on `reg.H/L = imm16`, a word's in the data); one to
  an address outside the module, or more than 64 KB into the export it names;
- sections that don't fit together (code, constants, data, bss; the descriptor in the constants or data).

**What it can't see**: an address computed at run time (`P0 = R0; [P0] = R1`, a `JUMP (P0)`), so user mode and the
CPLBs stay the protection; the check stops the plain cases before a module runs, and names them for its author.

**Bad objects** (`tools/test_modcheck.py`, in `scripts/check.sh`): 29 sources (assembly, and C reading SWRST and
writing IMASK by address), each linked with drive's objects as mkjmod links any module. Each is refused by mkjmod,
then built unchecked into `build/bfin-sim/badjmod/NAME.jmod` and refused by the loader's code (run on this computer
by `jimos-modcheck`, tools/modcheck) with the same words. The 36 module files of the tree pass both; so do the SDK's
scaffolds. `tests/test_modfile.c` has the unit cases (instructions, jumps, relocations) on the host and Blackfin.

Found on the way: the loader's layout check used `sizeof(jim_module)`, the host's 64-bit size when run on a
computer; now `JIM_MODFILE_DESCRIPTOR` (280, asserted on the 32-bit target).

**On the unit** (jimos-os-isolatetest from RAM, each bad file pushed with `jimos module push FILE.jmod`): all 29
refused by the loader, in the log with the same words ("org.jimos.drive refused: its code: RTI at +0x388", "...: an
address in the processor's registers at +0x388", "...: a jump, call or loop to outside its code or into an
instruction at +0x388"); the good one "loaded org.jimos.drive (usb), isolated". The push's own answer cuts the reason
at about 48 characters; the log has it whole.

## E251: A module's bus error stops the module, not the OS (2026-12-09, harden lane)

**The manual.** PRM rev 2.2 pp. 4-71 to 4-73: the hardware error interrupt (IVHW, level 5) is raised when a bus
controller can't complete a transfer; RETI isn't the instruction's address ("a number of core clock cycles before");
HWERRCAUSE is SEQSTAT's bits 18:14 (Table 4-11: 0x02 a system MMR, 0x03 "an access was attempted to reserved or
uninitialized memory", 0x18 RAISE 5). ILAT is cleared by writing 1 with the IMASK bit 0 (p. 4-41). HRM rev 1.2 p. 7-7
("Error Detection") and p. 7-26: an access above the SDRAM's size "results in an internal bus error and the access
does not occur".

**Before:** in a main-loop call IVHW was unmasked and went to the crash report (a restart); in an audio-path call it
was masked, stayed latched and fired in the core's handler after the call: a restart blamed on the core.

**Now** (isolate_entry.S): the user-mode mask has IVHW if the caller had it; EVT5 is `_jim_op1_hwerr`. Taken in user
mode with a call open and HWERRCAUSE 0x03, it ends the call as a fault (cause 0x200 + HWERRCAUSE, `pc` RETI, "caused a
bus error near ..."). At every call's end (`.Lrewind`, after an SSYNC) a latched IVHW with cause 0x03 is taken as the
call's and cancelled. A call isn't made while one is latched already (the caller's). Anything else (cause 0x02 or
0x18, which user mode can't cause; supervisor context) goes to the crash report as before. What can't be told apart:
an error a handler or a DMA caused while a module's call was open counts as the module's.
Also: the async banks' ICPLBs lost CPLB_USER_RD (cache.c): a module jumping there takes a protection exception
(0x2B), never a fetch on the external bus.

**On the unit:** `bad_bus` reads 0x04000000 (the first address above the 64 MB) through a window only the test
gives it (a real module has no CPLB there: "read outside its memory"). From the audio path (returns at once) and from
the main loop (works on after the read): both "stopped: a bus error", cause 0x203, the main-loop one after 0 turns
of its loop (the error was taken before its next store); audio late 0, the OS ran on, every older bad-module test
still passed in the same run.

## E252: An isolated module's memory in pages, taken when a state or a bulk needs one (2026-12-09, harden lane)

PRM rev 2.2 p. 6-54 ("Memory Pages"): a CPLB page is 1 KB, 4 KB, 1 MB or 4 MB. Before, a module got a home at load
(a 4 KB page if four states fit, else one of six 1 MB pages) and a bulk: ten synths of the default set (states
1.0-1.5 KB) each wanted a 1 MB page, loaded or played.

**Now** a module holds up to six pages, each one CPLB's size, taken when a state or a bulk doesn't fit a page it has
(4 KB for up to 4 KB; 1 MB above; the second arena page's 4 MB whole for more than 1.5 MB; a smaller one if none is
free, as the ABI allows a bulk) and given back when nothing in it is in use. Loaded but placed nowhere, it holds
none. The windows stay two (DCPLB 14, 15): the two pages its calls last touched; a call that touches another of its
pages takes a miss, and crash_entry.S puts that page in (the domain's table is in the core's write-back page, entry
1, locked). `JIM_ISOLATED_MAX` 40. init() from the main loop has its own budget, 400 ms (fabric's table build is
100 ms; it overran the 100 ms one when audio was busy).

**On the unit** (jimos-os-isolatetest: no payload, storage never mounted; the 36 module files pushed, 31 isolated, the
tape, mixer, recorder and the two utilities `--privileged`): the synth's place walked through all ten synths, 3 s
each, played over USB, the reverb isolated in the chain: every one placed (200-400 us; belt's first, its 1 MB
cleared, 9 ms; fabric with its tables 103 ms) and played; audio late 0; DCPLB misses 4 000-6 000 a 10 s (the test's
own good/empty pair: 1 730). Reverb isolated 91-92 per mille. With no 1 MB page free a bulk gets a 4 KB page (fabric
then plays without its tables: its own rule for a short bulk).

## E253: An isolated call's cost, by stage (2026-12-09, harden lane)

CYCLES stamped into the frame at each stage (isolate_entry.S, `JIM_ISOLATE_STAMPS`, off in what ships). The cheapest
empty main-loop call, device cycles, before: C before the entry 163, entry to the RTI 143, the module and its
exception back 83, the exception's work 94, to IVG15 35, IVG15 to the RTS 73, C after 72 (663 with the stamps; 631
without, E224). The events themselves are 15-20 cycles each; the rest is plain instructions at about 2.5 cycles each,
MMR accesses the dearest.
Cut: the timer armed with two MMR writes when no call is open (it is stopped and nothing is latched then); DCPLB_STATUS
and the fault address read for a fault only; L0-L3 and the loop counters not cleared on the way in (the caller is
compiled C); the result's fault fields copied only for a call that didn't return; the arguments copied as many as
there are. **After, without stamps: main loop 589 cycles (631 before, -7 %); audio, mean in the running test 805
(about 860 before), 617 at its cheapest.** What is left is three events and about 200 instructions; the SSYNC and
ILAT read of E251 are in these figures.

## E254: An isolated module's static variables in its own memory (2026-12-09, harden lane)

Found with E252's walk: bricks, collage, fabric, gears, hottub, sink and toad "wrote outside its memory" at their
first draw. Their `.bss` (a path and its words, 0.8-7 KB) was in their block, with the code, which user mode only
reads. (Before, only modules without static data had been drawn isolated.)

**Now** mkjmod lays the data out 32-aligned after a 32-byte gap and refuses a reference that lands on the other side
of the data's start from its symbol; the header's requests bit 1 (`JIM_MODFILE_DATA_APART`) says so. The loader links
an isolated module's file a second time with its data and bss in its own memory (`jim_isolate_statics`: one page, or
up to 16 small pages in a row, kept from its load to its close; `jim_modfile_link_apart`). A privileged module's stay
in its block. On the unit: all ten synths draw and play isolated (E252's run).

**The metronome** was refused isolated ("a choice's name is outside its file"): its groove names are the library's
`jim_groove_names`, an export. The check lets that list through; it loads isolated.

## E255: The arena's second page: the trade (2026-12-09, harden lane; the owner decides)

With E252 the arena's use is: MB 0 of the first page 255 small pages (states, small bulks, static data); MB 1 the
draw window; six 1 MB pages for anything over 4 KB, two in the first page and four in the second (0x01C00000, taken
from the bulk pool in E235: the tape 27 MB, 39 s; before, 31 MB, 45 s).
- **Keep both** (as built): six bulks over 4 KB at once (or two and one of 4 MB: a drum sampler's 2.1 MB whole).
- **Give the second back** (`ARENA2 0` in isolate_ops.c, op1.ld's bulk back to 31 MB): the tape's 45 s again; two
  bulks over 4 KB at once, each at most 1 MB; the default set has eleven modules that want one (belt, delay,
  drumsampler, eq, fabric, fwfft, halo, library, moon, reverb, sampler; 7.3 MB together), so an isolated set could
  play two of them.
- Not built: 1 MB pages shared by small bulks (eq's 12 KB and fwfft's 13 KB each take a whole one today).
The default set ships privileged, so today the second page serves only modules the owner hasn't granted.

## E257: The transport service; `config.state`, `config.post`, `jim_state` and the actions out of the module ABI (2026-12-09)

ADR 0020's biggest move, as E247 set it out. `config->transport`, a `jim_transport_service`; capability `transport`
(bit 14, `JIM_MODFILE_CAP_TRANSPORT`), Open, given on every platform.

**The table** (`jim/module.h`):
- `state`: a `jim_transport_status`, what `jim_state` was without the `transport.` level: `serial`, `clock` (`tick`,
  `tick_fraction`, `frames_per_tick_q16`, `bpm_x100`, `beats_per_bar`, `running`), `rate_q16`, `grid_q16`,
  `tempo_x100`, `armed`, `recording`, `changed_by`, `groove`. The same memory published the same way: the audio path
  writes it before each chunk under its serial, so `process()` and `handle_event()` read it still;
  `jim_transport_read` (what `jim_state_read` was) is the main loop's consistent copy.
- `who`: this module, as `changed_by` names it.
- Requests: `set_tempo`, `set_meter`, `set_rate`, `start`, `stop`, `arm`, `record`, `locate`, `set_groove` (helpers
  `jim_transport_tempo`, `_meter`, `_rate`, `_start`, `_stop`, `_arm`, `_record`, `_locate`, `_groove`). Each is
  checked where it is asked (a meter outside 1-16, a rate of 0, a locate past 2^31 - 1, an unknown groove or an amount
  outside -100..100: -1), then posted as the reducer's action; a tempo or a rate out of range is kept within it by the
  reducer, as before.

**Out of the module ABI:** `config.state`, `config.post`, `jim_state`, `jim_transport` (the struct), `jim_state_read`,
`jim_action`, `jim_action_type` and every `JIM_ACTION_*`, `JIM_GROOVE_ACTION`, `JIM_SAFE_AREA_ACTION`. The actions, the
queue and the reducer are as they were, in `core/os/src/state.h` (ADR 0012 amended): the shell still posts them for
the keys, and a service's request is one. Isolated `post` and its `real_post` are gone with them: every action in an
isolated call's queue is a service's request now, handed to `jim_services_request`.

**Who asks.** `post` took the module's state pointer and the core looked up its slot (`sender`), so `changed_by` was a
slot + 1; but an effect's slot moves when another is put before it, and no module could know its own number. Now a
transport table is a module's own (`services.c`'s `given_t`, 72 sets in SDRAM: one for each module the loader can
hold and a few for modules linked in), and `who` is its set's number:
- privileged: the table's function posts with the table's `who`;
- isolated: the function only writes the call's queue; after the call the core finds the set of the module whose call
  it was (never what the queue says) and posts as that. A module the core never gave a set is refused.
- A set is a module's from its first config until it is unloaded (`jim_services_forget`, from `modules.c`), and a
  freed set is taken again only after every other, so a module running out its last chunks reads its own.
- It is per module, not per copy: two delays share a `who`. No module uses it yet (the tape tells its own change by
  what it last asked, which survives another request landing in the same chunk); the status utility shows it.

**Modules moved** (each declares `"capabilities": ["transport"]`): the tape, endless, the arpeggiator, the metronome
(the tempo page), the delay, the LFO and fwfft. Their tests: `tests/support/state_host.h`'s `host_transport` (requests
through the core's reducer at once, as `host_post` did) and the new `tests/support/transport_quiet.h` (a clock to
read, requests taken and dropped; exported with the SDK's test support).

**Cost** (Blackfin simulator cycles, compiled code in L1, a 128-frame block; not measured on the unit):
`bench_os_audio` one channel heard 4762 -> 4744, two 6449 -> 6431, with the platform's input 7822 -> 7804: 18 cycles
less a block (the state published field by field instead of a struct copied and two fields overwritten). `bench_time`
(endless, the arpeggiator and the metronome reading the clock through the table's state) and `bench_tape` are the same
to the cycle. L1: code 45344 -> 45216 bytes (`sender` and `post` gone), data 15440 -> 15384. The stack's worst case is
unchanged: 3676 of 4080.

**Isolate.c's edits** (the isolation lane's file): `jim_isolate_request` writes the queue itself (`iso_post` gone);
`end()` hands every action to the services; `jim_isolate_config` no longer touches `post` or `installed`.

**Tests:** `tests/test_services.c` (given only with the capability; a module's own table and `who`, the same at every
config, another module's another; each request checked, posted with its `who`; isolated: only the queue during the
call, posted after as the module whose call it was whatever the queue says, refused without the capability or without
a table; the sets given back and taken again last); `tests/test_graph.c` (through the real core: every request, the
state a chunk later, `changed_by` the module's and then 0 for the core's own, the 17th request of a chunk refused,
`jim_transport_read`); `tests/test_state.c` on the reducer as before; the seven modules' own tests;
`tests/ui/services_isolated.jss` (the tempo page as an ungranted file: its tempo and groove through the queue, the
state and who asked on the status utility's page). The existing sessions' goldens are unchanged.

## E258: The screen service, and `screen-set`, the first Asked capability (2026-12-09)

**`config->screen`**, a `jim_screen_service` with only a state (capability `screen`, bit 15, Open): `width`, `height`,
`safe_x0`, `safe_y0`, `safe_x1`, `safe_y1`, `refresh_us`, `refreshes`.
- Kept by `services.c`'s `screen_step` every main-loop pass from what the UI kit holds (`jim_ui_screen`,
  `jim_ui_safe`: the shell sets both) and `jim_hal_refreshes` (already called by the shell each frame: no new platform
  access). The safe area is kept inside the screen.
- `JIM_SIGNAL_SCREEN` is the safe area; the refresh count is not signalled.
- **Not in it:** whether the module's own page is showing. That is each copy's own (a delay on two channels has two
  pages), and a service's state is shared: it stays the contract's `JIM_EVENT_SHOWN`. `jim_ui_safe()` stays in the UI
  kit for drawing (25 modules lay out with it); the service's state is the same rectangle for a module that isn't
  drawing.

**`config->screen_set`**, a `jim_screen_set_service` with one request, `safe_area(left, top, right, bottom)`
(`jim_screen_set_safe_area`): capability `screen-set` (bit 17), ADR 0020's **Asked** tier.
- It replaces `JIM_ACTION_SET_SAFE_AREA` through `config.post`. The request is checked where it is asked (each side
  0-255, at least half the screen left each way) and again by the shell when it applies it, as before.
- **Its own table, null until granted**, rather than a function of `config->screen` that refuses: one capability is
  one pointer, and a module sees at `init` whether it may.
- **The grant.** The grants file doesn't hold capabilities yet (ADR 0020's consequences). Until it does, the grant of
  privileges stands for the Asked tier: `modules.c` takes `JIM_MODFILE_CAPS_ASKED` out of the capabilities of a file
  that loads isolated, and says so in the log ("not given: what its file asks that the owner grants (screen-set)").
  The default set is granted (seeded), so the safe-area finder has it; a module linked in (a host test's) has
  everything. The isolated path is built (the isolated table, the queue, `jim_services_request`'s check) and tested,
  and no isolated module reaches it until capabilities are granted one by one.
- `modules/safearea` reads `config->screen` and asks `config->screen_set` (`"capabilities": ["screen",
  "screen-set"]`). `tests/ui/safe_finder.jss` passes unchanged, its goldens too.

**Tests:** `tests/test_services.c` (reading is given without setting and setting without reading; the state following
the UI kit and the platform, kept inside the screen; the signal moving with the safe area and not with the refreshes;
the request packed, refused over 255 or leaving too little; isolated: through the queue, refused after the call
without the capability or leaving too little); `tests/ui/services_isolated.jss` (the drive's code under a manifest
declaring `screen-set`, pushed ungranted: loaded isolated, the log's line).

## E259: The system service; the status utility's second page (2026-12-09)

`config->system`, a `jim_system_service` (capability `system`, bit 16, Open), read only.
- `state` (shared): `os_version` ("0.1.4", `jim/os.h`'s `JIM_OS_VERSION`) and `os_version_number`, `abi`, `unit`
  (the unit's name: null, JimOS keeps none), `fast_free` of `fast_bytes` (the shared fast memory, `jim_mem_fast_free`)
  and `big_free` (the largest free block of big memory, `jim_mem_big_largest`), asked once a second. Roles' own shares
  aren't counted.
- The table is the module's own (the same set as its transport table): `id` (its descriptor's), `version` (its
  file's, from the header; 0 for a module that isn't a file: `jim_os_module_version`, new), and `installed`,
  `installed_count`: ADR 0015's list, which was `config.installed`, for a utility that isn't isolated (other modules'
  descriptors aren't an isolated module's to read). `modules/stack` reads it there (`"capabilities": ["system"]`).
- **No signal.** A first version signalled the memory figures. It shifted when frames were drawn (a redraw each time
  the figures moved) and `tests/ui/gears.jss`'s golden of the turning gears differed by a frame's rotation: a page
  showing the figures says `animating` instead, and no golden changed.
- Not built of ADR 0020's row: storage used and free (with `storage`), each loaded module's privileges and CPU share.

**`modules/status`** 1.1.0: a second page (orange turned) with the three new services: the transport (tempo, meter,
playing, bar and beat, rate, who changed it last: "the core", "this" or "module N"), the screen, JimOS's version and
ABI, its own id and version, the free memory. New golden `tests/ui/golden/status-system.png`, looked at (six rows,
nothing under the bottom bar); `status.png` is unchanged.

**What is left in `jim_module_config`** that is not a service table:
- the contract's: `max_frames`;
- memory: `bulk`, `bulk_bytes`, `idle_scratch`, `idle_scratch_bytes`, `audio_scratch`, `audio_scratch_bytes`;
- `samples` and `motion`: services in ADR 0020's catalogue already shaped as tables, not yet behind a capability
  (`samples` is given to every module that isn't isolated, `motion` by `JIM_FLAG_MOTION`);
- `tracks` and `album`: the mixer's track count and the recorder's ring, by flag and privileged-only, until ADR
  0020's `tracks` and `album` services.

**Unit checks to do** (none done: another lane holds the unit): the default set loads with its new manifests (the
tape, the sequencers, the tempo page, the delay, the LFO, fwfft play and sync as before; tap tempo, the tape's speed
on the tempo page, a count-in); the safe-area finder moves the safe area and logs it; the stack lists what is
installed; `jimos module push modules/status --privileged`, its second page: the refresh rate about 42 hz, the memory
figures, "by" following a tempo set on the tempo page and a key; an ungranted copy of the metronome pushed runs
isolated and sets the tempo; the audio path's load against E247's.

**What the remaining services will take** (not built):
- `storage`: `data/<module id>/` through the store (list, read, write, remove; main loop only, a piece a call, as
  `samples` reads); a per-module table (the set that holds `who` and `id` has the id for the folder); the first
  capability that needs its own grant, so the grants file's `<crc> <id> <capability>...` and `install --grant`.
- `midi`: the core's MIDI in as a state or a queue a module reads, and send requests (notes, controllers, clock)
  queued for the platform's USB MIDI out, which needs a HAL call for sending from the main loop.
- `tracks` and `album`: `config.tracks`, `process_tracks`' buffers and `config.album` behind tables, and the
  isolation lane's part: the tracks' buffers and the album's ring lent in the call's exchange, so the tape, the mixer
  and the recorder can run isolated (ADR 0019's list of what can't).
- `motion` and `samples` behind capabilities (bits and a manifest line each; `samples` isolated needs the read to go
  through the call's queue or the main loop), and `time-set`, `output-set` as `screen-set` is: a table each.
- An isolated utility: its state is the core's today, which is why `screen-set` has no isolated user to grant.

## E263: The radio's ERR at power-up: TE-BOOT's AM property, no longer sent (2026-12-09, follow-up lane)

On the unit the log said "radio: a command answered ERR (an argument it doesn't take)" at every power-up of the
receiver, before the first tune.

**Which command.** `SET_PROPERTY 0x3302 = 0`, one of the eight properties TE-BOOT's function test sets (E208). E210
named it already when the receiver was first powered: it has been sent since the driver's first version (4abc040,
E210) and through E213 (7884eb1); E243 (the radio service) changed who asks, not what is sent.

**Why** (AN332 207003A; pages counted from the PDF's first):
- Table 6, p13: status bit 6, ERR, is "Error"; each command's text (p20 and on) says it "is set if an invalid argument
  is sent". The command is not carried out.
- Table 9, p70 (the AM/SW/LW receivers' properties): 0x3302 is AM_SOFT_MUTE_MAX_ATTENUATION, for the Si473x. Table 5,
  pp7-12 (the FM receivers' properties) has no 0x33xx. The unit's part is an Si4704, FM only (E210: GET_REV).
- Its FM twin is 0x1302, FM_SOFT_MUTE_MAX_ATTENUATION (p8, default 16 dB). TE-BOOT doesn't send it and neither does
  JimOS: it would be a new write, and nothing asks for it (soft mute acts only below the SNR threshold, which
  TE-BOOT's 0x1303 = 0 puts at 0 dB).

**The fix** removes a write and adds none: the property is out of `radio.c`'s list and out of `twi_allowlist.def` (a
string nothing sends any more). The ERR line now names the command by its first four bytes, should one ever come.

**On the unit** (jimos-os-nostore from RAM, then jimos-os-isolatetest with the FM module pushed): "power up: FM
receive, the crystal, analog out", then "tuned: 88.1 MHz, RSSI 46 dBuV, SNR 8 dB" 0.7-0.9 s later, no ERR line
between; seek and tune as before (90.3, 92.8, 101.6, 102.1 MHz found; the band's end said).

Left as it is: `radio.c` sends 0x1303 = 0 twice (once where TE-BOOT's de-emphasis was); harmless.

## E264: The input's level with the radio: the meter is right, 90.3 MHz was quiet; the volume's 0 % was the knob (2026-12-09, follow-up lane)

The status utility had read "input: fm radio, 3 dB, heard; level -60 dB" on a station with signal, and "output ...
volume 0 %; level -60 dB".

**Where the level is taken** (`core/os/src/audio.c`, `jim_os_audio`): each chunk, the platform's input (`in_left`,
`in_right`, handed over by `jim_os_audio_in` before the block) goes through the input place's module, and the peak is
taken from what that module puts out (`level_of`), before monitoring: the same samples a sampler hears and, heard, the
master gets. The FM module copies its input to its output. Nothing between the codec's words and the meter but the
platform's trim (unity at these gains).

**Host test** (`tests/test_graph.c`, `test_input_level_module`): a pass-through input module in the input's place, a
square wave of a known size as the platform's input (0x0001, 0x0036, 0x00C6, 0x2000 and 0x7FFF of 0x7FFF, the other
channel at half): the service's `peak` reads exactly that size, every chunk is handed the input, the level falls to 0
when the input stops, and is 0 while the module puts out silence.

**On the unit** (jimos-os-nostore from RAM, the input's gain 0 dB, the FM module privileged; the platform's own 10 s
input peak in the audio line beside the service's level on the status page):

| Tuned to | RSSI, SNR | Input peak, 10 s (of 0x7FFF) | dBFS |
|---|---|---|---|
| 90.3 MHz | 52-53 dBuV, 22-27 dB | 0x0027, 0x002B, 0x0021, 0x0023 | -58 |
| 90.9 MHz (no station) | 26, 0 | 0x180C, 0x1B27, 0x1AA8 | -14 |
| 92.8 MHz | 37, 9 | 0x18E4, 0x0DAE | -19 |
| 102.1 MHz | 36, 9 | 0x0F39, 0x0F94 | -18 |
| 107.9 MHz (the band's end, no station) | 24, 2 | 0x136E, 0x14A9 | -16 |

The status page on 90.3: "level silent" on the input and the output; on 102.1: "-30 dB" on both, the bars moving.
- **So the meter measures the radio's sound.** 90.3 MHz, the station every earlier reading was taken on (E212: 0x0026
  at 0 dB, "next to nothing reaches the codec"; E232: 0x00B2-0x00C6), carries a strong signal and very little
  sound at these times; other stations read 40 dB more and the empty band's noise more still. E212's worry is
  answered: the receiver's output reaches the codec at a healthy level.
- **The volume's 0 % was right:** the log at start said "knob 234: gain 0/32767": the knob was fully down (0xEA, the
  low end of E65's span; 22 is fully up). `jim_volume_position` is the knob's travel over that span, per mille.
- The page's words are the 6 dB step at or below the level ("-60 dB" is -60 to -54), and its "silent" under -60 dB.

Nothing was wrong in the meter; the test above is new.

## E265: A module that arrives fills its kind's empty place; the input's place too (2026-12-09, follow-up lane)

On an image with no modules, after an input module was pushed, the input's page said "no inputs installed" until the
inputs list was opened and a row chosen.

**Why.** `apply_defaults` (modules.c) filled the tape, the mixer, the two sources, the clock and the album, never the
input, and ran only after a reading of the modules folder, never after a push. The input's first choice was os.c's
`use_source(0)` in `jim_os_start`: in the simulator the folder is read before that, on the unit after it (os_main.c
starts the OS, then the main loop reads the folder), so on the unit even the default set started with no input
module until a cable or the list chose one.

**Now** `apply_defaults` has the input's place (the inputs list's first row: the route to none first, the module put,
the state's row 0), and the main loop calls it again when a module has entered since it last ran (`mods.arrived`, set
in `enter`; not while the first reading or a scan is under way). It fills only a place that has no module: a choice
the owner made is never replaced.

**Tests:** `tests/ui/push_fills.jss`: no modules; an input pushed is the input and its page shows; a second input
pushed changes nothing; the owner chooses it and a third pushed doesn't take the choice away; a synth pushed plays; a
second synth pushed is only listed. The 72 other sessions pass unchanged (the first start's log has one more line,
"module: input: mic").

**On the unit:** jimos-os-nostore: "module: source: mic", "module: input: mic" at the first reading, before "36
modules loaded". jimos-os-isolatetest (no modules), `jimos module push modules/input_radio`: "loaded
org.jimos.input.radio (usb), isolated", "source: fm radio", "input: fm radio", the receiver powered and tuned; the
mic key showed the FM page at once ("input / fm radio", signal 38 snr 7).

## E266: The push's answer whole (2026-12-09, follow-up lane)

`jimos module push` printed the unit's reason for a refusal cut short (E250). Two limits: request 15's reply is one
64-byte packet (2 bytes of state, 61 of text), and the core kept the last line in 96 bytes.

**Now** the core keeps the whole line (160, as the log's), and request 15's value and index name the character the
reply's text starts at: a reply is 2 bytes of state and up to 62 of text, and the tool (`reply_text`,
tools/jimos_module_loader.py) asks on from where it is until a reply comes short. An image from before never fills a
reply, so the tool never asks it twice.

**Tests:** tools/test_jimos_usb.py (in check.sh): answers of 0, 48, 62, 63, 101 and 124 characters come whole, one
read for each 62; an older image's 61 are taken as they are.

**On the unit** (jimos-os-isolatetest, E250's bad files pushed): "the unit: org.jimos.drive refused: its code: a
jump, call or loop to outside its code or into an instruction at +0x388" (101 characters), "... an address in the
processor's registers at +0x388", "... RTI at +0x388": each the log's line, whole.

## E267: Small bulks in small pages, measured; a replaced isolated state freed (2026-12-09, follow-up lane)

E255 left it open: a bulk over 4 KB took a whole 1 MB page (eq's 12 KB, fwfft's 13 KB), six such pages in all, and
with none free a bulk got 4 KB.

**The clean way was already there**: E254's runs, small pages in a row held as one piece of a module's memory, each
put into a window as it is touched (`JIM_OP1_TAKE_RUN`, crash_entry.S's `.Lmiss_page`; PRM rev 2.2 p. 6-54: a page is
1 KB, 4 KB, 1 MB or 4 MB, so anything between 4 KB and 1 MB is several 4 KB pages or one 1 MB page). No new CPLB
entry, no new handler: `jim_op1_isolate_take` (platform/op1/src/isolate.c) now also gives a run
- to any need of 4 to 16 KB (`RUN_PREFER`, 4 pages), rather than a 1 MB page;
- to a larger need when no 1 MB page is free: up to 64 KB (`RUN_MAX`, 16 pages) instead of one 4 KB page.

**What a run costs** is a miss for each of its pages a call touches beyond the two windows. On the unit
(jimos-os-isolatetest from RAM; gears, eq and the reverb pushed isolated, into the synth's chain, a note every half
second, the effect's page on screen; three builds differing in `RUN_PREFER`):

| | per mille of the audio | data misses a second |
|---|---|---|
| eq, its 12 KB in a 1 MB page (`RUN_PREFER` 0) | 16-17 | 293 |
| eq, its 12 KB in 3 small pages (as built) | 16 | 559 |
| reverb, its 59 KB in a 1 MB page (as built) | 90-91 | 174 |
| reverb, its 59 KB in 15 small pages (`RUN_PREFER` 16) | 111 | 48 800 |

- The eq: 266 more misses a second (0.8 a block: the analyser's ring between the audio path and its page's drawing),
  nothing on the load's meter.
- The reverb's lines are spread over all its pages and each call touches most of them: 142 misses a block, 21 per
  mille more (23 %). From the two: **a miss costs about 170 cycles** (21 per mille of 1.16 M cycles over 142).
- So 4 pages is the limit for taking a run by choice; over that a 1 MB page is worth its megabyte. The run as a last
  resort costs a module with scattered memory about a quarter more, against running with 4 KB of a bulk it asked 59 KB
  of (the reverb's lines cut to a fifteenth).

With it the default set's eleven modules that want big memory (E255) need nine 1 MB pages, not eleven, for six.

**A leak found on the way.** The test image's walk put gears in the synth's place every 3 s; the thirteenth time:
"refused: no memory for its state", and every time after. `collect()` (audio.c) freed a replaced place's state and
bulk with `jim_mem_free` alone, which ignores an isolated module's own memory: its pages filled with states nothing
used (six pages, two states each). It now frees through `unalloc`, as a removed place does. On the unit: gears placed
37 times in 110 s, none refused.

**Not done:** 1 MB pages cut into 4 KB pages for more small pages than the first megabyte's 255 (a second pool; the
miss handler finds a page by its domain, not by where it is, so only the allocator would change): no need seen yet.

## E268: An unloaded isolated module's requests: can't pass the capability check (2026-12-09, follow-up lane)

Read from the code, untested until now: `jim_os_module_capabilities` gives a module pointer the loader doesn't list
every capability (the rule for a module linked into a host test). An isolated module file is taken off the loader's
list when it is unloaded, while its isolation stays open until the audio path has let go and a few frames were drawn.
Could a request from its last calls pass, the Asked `screen-set` included?

**The path can't reach it:** `jim_os_module_unload` queues the change (`jim_audio_replace`) from the main loop; the
audio path takes its queue before a block's first chunk, and a call's requests are handled as the call ends
(`isolate.c`'s `end`). So no call of the module is made after the unload returns, and none of its requests is left
over. `tests/test_graph.c` (`test_unloaded_isolated_requests`): an isolated module without capabilities that writes
an input-gain and a safe-area request into its call's queue on every `process()`: refused while loaded; unloaded, it
is never called again and nothing changes.

**The check itself did answer wrongly**, though: asked in that window, it gave the unlisted pointer every capability
(the same test, asking directly: a request in its name was posted). Closed twice over:
- `jim_os_module_capabilities`: a module that is isolated and not listed has none;
- `end()`: a call's requests go to the services only while the module's isolation is open.
A module linked into a host test (not isolated, not from a file) keeps every capability, as before.

## E269: The transport, screen and system services on the unit (2026-12-09, follow-up lane)

RAM runs and pushes only, from the branch rebased on aa05501 (E257-E259 merged) with E263-E268; the storage never
mounted (jimos-os-nostore, jimos-os-isolatetest). Screens read with `jimos screenshot`, keys sent with `jimos do`.

**jimos-os-isolatetest, every module of the tree pushed** (37: 31 isolated; the tape, mixer, recorder, safe area,
stack and status `--privileged`): each answered "loaded ... (usb), isolated" or "privileged"; no "not given", none
refused, none stopped. The fixed places filled as their modules arrived (E265): "source: drumsampler", "input: line
in", "source: tempo", mixer, recorder, tape.
- **The metronome, ungranted, isolated, sets the tempo:** on the tempo page blue -30: "90.0"; the status utility's
  second page: "90.00 bpm 4/4 stopped", "by module 2".
- **The stack** lists what is installed: "synths 4: belt, bricks, collage, fabric, memory 864 B" as its page scrolls.
- **The safe-area finder** moved the safe area there too (left 4).

**jimos-os-nostore** (the default set from the image, privileged):
- **The status utility pushed `--privileged`** (1.1.0), second page: "120.00 bpm 4/4 stopped", "bar 59 beat 2 rate
  1.00 by the core", "320x160 safe 0,0,317,147 42.2 Hz", "0.1.4 abi 1", "org.jimos.status 1.1.0", "fast 0.5 KB of
  3.3 KB big 5.4 MB". The display line: 422-423 frames in 10 s (42.2 a second), draw mean 0.21 ms.
- **"By" follows a tempo change:** blue +10 on the tempo page, then the status page: "130.00 bpm", "by module 3".
- **Tap tempo:** the tempo key four times, half a second apart, on the tempo page: "tap", 130.0 became 120.0.
- **The tape moves the tempo:** white +12 on the tape's page; the tempo page: "240.0", "set 120.0 / tape speed".
- **The safe-area finder:** blue +3, green +2: "safe: left 3 top 2 right 316 bottom 146 rect 3,2,317,147"; the
  status page: "safe 3,2,317,147". (Until the next start; nothing stored.)
- **Endless, the arp, the lfo and the delay** were put and drawn (the sequencers list "endless on", the arp's page
  "1/16, 12 ticks"; the lfo's page; the delay's with sync "1/8."), and the arp played a held chord. **Whether they
  keep time was not shown:** the sound recorded over USB (`jimos record`) at 120 and at 60 bpm gave 27 and 22 note
  onsets in 6 s (48 and 24 expected) from a detector the gears' sound and the delay's echoes confuse. To hear, or to
  measure with a click-like sound.
- **The audio load with the output's level measured** (E247: 11.3 cycles a frame in the simulator, 1.2 per mille):
  a note held, the render's mean 93-101 per mille before the status utility was given the output service, 99-102
  with its page open. Within the line's spread: no more than about 1 per mille, as predicted.

**Seen on the way:** the status page said "by the core" again after the safe area was set. The reducer writes
`changed_by` for every action it accepts, the safe area's and the input's included, not only the transport's
(state.c's last line): a module that tells its own tempo change from another's by `changed_by` sees "the core" after
any such action. Left as it is; for the owner of the transport service to decide.

## E270: The storage service: a module's own folder (2026-12-09, grants lane)

`config->storage`, a `jim_storage_service` (capability `storage`, bit 20, **Asked**): `data/<module id>/` on the
unit's storage, through the core's store (ADR 0011).
- Requests: `list(index, &entry)`, `read(name, offset, into, max)`, `write(name, data, bytes)` (the whole file,
  replaced: the store's old-or-new), `remove(name)`. State: `done`, `result`, `quota`, `used`, `files`.
- **Names:** the store's rule for a file name (a-z, 0-9, space, `.`, `_`, `-`; not starting with a dot), at most 24
  characters. No slash can pass, so no path and no folder. The id is checked the same way before it is a folder name.
- **Sizes:** a file 32 KB, 32 files, 256 KB a module (`JIM_STORAGE_QUOTA`: the default, a constant for now), a read
  8192 bytes at most (the size of a piece of a sample read; how long it holds the main loop is to measure on the unit).
- **Writes are rationed:** the flash wears, and the quota bounds space, not how often a file is rewritten. A
  module has 16 writes or removes at once and earns one more every 4 seconds (at most 21600 a day), counted by
  the core where the request is carried out, isolated or privileged; past it, `JIM_STORAGE_TOO_OFTEN`. The
  figures are a first choice for the owner to set (`JIM_STORAGE_WRITE_BURST`, `_WRITE_EVERY_S`).
- **Failures are codes** (`JIM_STORAGE_BAD_NAME`, `_NOT_READY`, `_NO_FILE`, `_TOO_BIG`, `_FULL`, `_FAILED`,
  `_NOT_NOW`, `_REFUSED`), never a stop.
- **Where from:** `idle()` and `background()`. Every request is answered `JIM_ASKED` and carried out when the
  callback has returned; then `done` counts up and `result` is the answer.
  - An isolated module's request goes into a queue of two at the end of the call's exchange (`jim_isolate_ask`); when
    the call has returned the core copies each ask once (`asks_carried`), and `jim_services_ask` checks the module's
    capability, that its pointer and length lie in its own memory (`jim_isolate_owns`), the name and the sizes.
  - A privileged module's waits in the core (two at most) and `jim_services_asked` carries it out after the modules'
    `background()` calls and after `idle()`; refused on the audio path (`jim_audio_in_path`).

**The stack found it, twice.**
- A first version carried an isolated module's asks at the end of every main-loop call. `check_stack.py` then had the
  main loop 2808 bytes deep and the audio interrupt 1688 (the path through `jim_isolated_init` while a module is put,
  down into the file system): 416 bytes over. Now only `idle()` and `background()` may ask (isolate.c's `one`): 2608 +
  1064, 408 free, as before the service. From `jim_isolated_background` down the storage's deepest path is 896 bytes
  (`check_stack.py --from FUNCTION`, new).
- A first version answered a privileged module at once, inside its callback. `mkjmod` refused the keep module's file:
  "its background needs 744 bytes of stack with what it calls, more than a module's may have (128)". So a privileged
  module's request waits for the main loop too, and the two kinds of module see the same service.
- `tools/stack_calls.json` lists the storage's and the system's new pointers; the table's fields are `list`, `get`,
  `put`, `remove` (the helpers `jim_storage_read`, `_write`), so no name is shared with the log's `write` or the
  samples' `read` in the SDK's count by name.

**`modules/keep`** (effect, `org.jimos.keep`, not in the default set): a level, and a trim it keeps itself in
`data/org.jimos.keep/trim` (a line of text, "70"), saved two seconds after the last turn, read back at its first
`background()`. It handles both answers; without the grant it works and forgets.

**Tests:** `tests/test_modstore.c` (names that escape: slashes, `..`, dots first, too long, empty; the quota and the
count; a file too big; reads in pieces; remove; another module's folder untouched), `tests/test_services.c` (null
without the grant or without a storage; privileged: waiting, carried by the main loop, dropped when unloaded; the ration: 16, then refused, one earned
after 4 s, never more than 16 after a long rest, reads not counted;
isolated asked and carried after the call; forged
asks refused: another module's memory, the core's, a length past its own, an op it has no capability for, a name with
a slash), `modules/keep/tests/test_keep.c`, and the session `tests/ui/module_storage.jss`: ungranted (the line,
nothing written), pushed with the grant (the file there after the two seconds), unloaded and loaded again (the trim
read back: 70), the owner's own edit of the file (42).

**Not done:** nothing on the unit. To check there: `jimos module install modules/keep --grant storage --target
device`, turn the trim, `jimos ls data/org.jimos.keep`, restart, the trim back; the same file without the grant
(the line in the log); how long a write holds the main loop (the screen's 42 a second while it saves); disk mode
while it wants to save (`_NOT_READY`, saved after).

## E271: The grants on the unit: the stack utility's second page (2026-12-09, grants lane)

What each installed module may do, shown on the unit (ADR 0020, section 1: "a yes on the unit" starts with seeing).
- **The system service** gives a utility that isn't isolated two more things beside `installed`: `module(m, &how)` (a
  `jim_system_module`: `privileged`, the capability bits its manifest `declared`, those it was `given`, and `asked`:
  the declared ones of the Asked tier) and `capability(bit)` (the manifest name). Null for every other module.
- **`modules/stack` 1.1.0:** orange turns to a second page, a UI kit list (`jim_ui_list`; orange scrolls it, as every
  list): a row a module, in the field's order, its value "privileged", or for an isolated module each Asked capability
  it declares ("storage" granted, "no storage" not), "open" if it asks nothing, "built in" if it isn't a file. Orange
  turned back past the first row is the field again. The Open capabilities aren't listed there (they are always
  given): `jimos module info` names them.
- Goldens: `stack-grants.png` is new, looked at (the list, keep selected with "no storage", the default set
  "privileged"). `stack-all.png` changed in one place, looked at: the stack's own row says "memory 864 b" (its state
  grew by the page's two fields).
- The page reads; it grants nothing. **Granting on the unit** would take: a yes/no page the core owns (ADR 0019's
  question for privileges is the model: `jim_os_module_asking` and its page), reached from this list by an orange
  click, so the list needs a request in the system service ("ask the owner about module M's capability C": the core
  shows its own page, the utility never decides); `jim_os_module_grant_caps` already writes the grants file and
  reloads the module. Not built: the owner asked for the page only.

**Tests:** `tests/test_services.c` (`system_only_with_the_capability`: the two functions for a utility, null for
others and when isolated; privileged, declared, given, asked; not a file), `tests/ui/stack_grants.jss` (keep pushed
ungranted: "no storage"; pushed with the grant: "storage"; the default set privileged; back to the field; the help's
"orange turn: grants").

**To check on the unit:** the page at the panel's rate while orange scrolls (a list of 36 rows built each frame); the
values against `jimos module list --target device`.

## E272: `motion` and `samples` behind their capabilities (2026-12-09, grants lane)

The last two pointers in a module's config that weren't given by capability.
- `motion` (bit 18, Open): `config->motion` for a module that declares it. `JIM_FLAG_MOTION` is gone from the module
  ABI (no module in the tree set it); the core asks the platform for the accelerometer only while a module given the
  capability is placed (`jim_services_motion`).
- `samples` (bit 19, Open): `config->samples` for a module that declares it; it was given to every module that wasn't
  isolated. `modules/library` declares it.
- **Isolated `samples`:** a table of the module's own whose `count`, `entry` and `read` go through the asks (E270):
  answered `JIM_ASKED`, carried out after `idle()` or `background()`, the entry or the frames into the module's own
  memory (checked), a read at most `JIM_SAMPLES_READ_MAX` (8192 bytes), `state->done` and `state->result`.

**Tests:** `tests/test_services.c` (`samples_and_motion_only_with_their_capabilities`,
`samples_isolated_are_asked_and_bounded`), `tests/test_graph.c` (the motion asked for only while a module given it is
placed), `modules/library`'s own.

**To check on the unit:** the library lists and plays samples as before (privileged: answered at once, nothing
changed in its path); a pushed module declaring `motion` reads the tilt.

## E273: Each Asked capability granted by itself (2026-12-09, grants lane)

ADR 0020, section 1: Open is given as declared, Asked needs the owner's yes for each capability, Privileged is
everything. Until now the grant of privileges stood for every Asked capability. (Built before E270-E272, which
use it; numbered after them: E269 was another lane's.)

**The grants file** (`system/privileged`, the owner's to read and edit in disk mode): a line is
`<crc> <id> privileged` or `grant <crc> <id> storage screen-set` (the Asked capabilities granted, by their manifest
names).
- **Why two kinds of line.** A first version wrote capabilities as `<crc> <id> storage`. The JimOS before this
  (0.1.4 as installed on the unit) reads any line that starts with a CRC as a grant of privileges and ignores what
  follows the id: a unit taken back to it, or running it from flash after a newer image run from RAM wrote the file,
  would have run a module granted "storage" as privileged. It skips a line that doesn't start with eight hex digits,
  so a capability's line starts with "grant", and a line starting with a CRC grants privileges or nothing in the new
  parser too. Found by reading the old parser before the first run on the unit; tested (`capabilities_granted`,
  `tools/test_module_grants.py`: no written line that starts with a CRC is anything but privileges).
- The old `<crc> <id>` (nothing after the id) reads as privileged, for good: no unit loses a grant. It is written back
  with the word the next time the file is written.
- A line whose words are none of them grantable is no grant (a first version wrote it back as the bare old form:
  privileged. Found by its test, before any commit).
- A grant is the file's: another CRC under the same id has none.

**The core:** `caps_given` (modules.c): what a file declares, less the Asked capabilities it wasn't granted. The
module loads either way; the log says `<id>: not given, until the owner grants it: storage`. A grants file that
changes reloads the modules whose capabilities changed (`caps_changed`), as it did for privileges.
`jim_os_module_grants(m, &declared, &given)` and `jim_os_capability_name(bit)` for a page that shows them.

**The tool:**
- `jimos module install DIR --target device` prints what the manifest asks and what it is granted; `--grant
  storage,screen-set`, `--grant all`, `--privileged`. `jimos module grant ID --grant ...` and `revoke ID [--grant ...]`
  for a file already there.
- `jimos module push DIR --grant storage`: the pushed copy alone, until power-off. USB request 15's value is 0x7E59
  with 12 bytes (the length, the CRC, the capabilities, masked to the Asked ones by the unit); 0x7E58 (privileged) and
  0x7E57 are as they were. The log: `<id>: granted to this pushed copy (push --grant): storage`.
- `jimos module list` has a column of what each module asks the owner; `info` shows asked against granted, and with
  `--target device` what the unit's grants file holds for it.
- The simulator: `module load PATH grant NAME[,NAME]`.

**Tests:** `tools/test_module_grants.py` (the file's forms, the old form kept, a changed CRC, unknown words; in
`scripts/check.sh`), `tests/test_isolate.c` `capabilities_granted`, `tests/ui/services_isolated.jss` (ungranted: the
line; pushed with `grant screen-set`: given).

**The stack:** `module_service` (os_main.c) is no longer inlined into `run`: 408 bytes free (404 before; the margin
400).

**Not done:** nothing on the unit (another lane holds it). To check there: an old grants file still grants; `install
--grant storage` writes the line and the module has its table after the restart; `push --grant`; a rebuilt file has
lost its grants.

## E274: The transport's `changed_by` changes only with the transport (2026-12-09, grants lane)

The reducer (`jim_state_reduce`, state.c) wrote `changed_by` for every accepted action. After another service's
request (the safe area, the input's gain, a radio tune) the transport's state said "the core" or that module, and a
module that had set the tempo, comparing `changed_by` with its `who`, took its own tempo for someone else's.
- Now only the transport's actions name their asker: tempo, meter, rate, start, stop, arm, record, locate, groove.
- `tests/test_state.c`, `test_changed_by`: six other services' actions, accepted and applied, leave it; each of eight
  transport actions sets it; an action refused or unknown leaves it (as before). The radio's and the take's tests
  expected the old behaviour and say the new.
- `modules/status`' second page ("by") reads it; no module in the tree decides by it yet. Its golden
  `status-system.png` changed there and was looked at: "by module 2" (a module asked the transport last in that
  session) where it said "by the core" (the last action of any kind was the core's, the input's route).

## E275: The grants on the unit, as far as a RAM run without the storage goes (2026-12-09, grants lane)

`jimos run jimos-os-nostore.ldr` (the gate passed; the default set from the image, privileged; the storage never
mounted), then pushes. Nothing installed, nothing written to the unit's storage.

**Why not the whole image.** A RAM run of `jimos-os.ldr` mounts the storage and seeds it: the unit's `modules/` would
get this build's files and `system/privileged` this build's grants, and the installed 0.1.4 would load them at the
next power-on. This build's files aren't that firmware's (the config and the system service grew; the stack 1.1.0
reads fields its table doesn't have there). That is an install by another name, so it wasn't done. The storage
service itself is therefore **not checked on the unit**: it needs the storage.

**Checked:**
- `jimos module push modules/keep --target device`: "asks storage: not granted (--grant storage): its storage service
  is null"; the unit: "loaded org.jimos.keep (usb), isolated", and its log "org.jimos.keep: not given, until the owner
  grants it: storage".
- `... --grant storage` (request 15, value 0x7E59, 12 bytes): "asks storage: granted on this pushed copy"; the log:
  "org.jimos.keep: granted to this pushed copy (push --grant): storage", "replaced org.jimos.keep (usb), isolated".
- keep put as the synth's effect, isolated: its page (level 100, trim 75 after orange -25), a note through it, 16 per
  mille of the CPU beside gears' 31. Its log: "no storage granted: the trim isn't kept". True in effect and wrong in
  its words here: the grant was given, the image has no storage, so the service is null either way. The module can't
  tell the two apart; the core's line could say which.
- The stack pushed `--privileged` (1.1.0), orange to its second page, to keep: the default set "privileged", keep
  "storage" (`jimos screenshot`). The list as in the simulator's golden.

**Still to check, with the storage (after the owner installs a release of this build):**
- an old grants file (bare `<crc> <id>` lines) still grants; the core writes it back with "privileged";
- `jimos module install modules/keep --grant storage --target device`: the line "grant <crc> org.jimos.keep storage";
  the trim turned, `jimos ls data/org.jimos.keep` shows `trim` after two seconds; a restart; the trim back;
- the same file without the grant: the log's line, nothing written; a rebuilt file has lost its grant;
- how long a write holds the main loop (the display line's gaps while it saves), and disk mode while it wants to
  save (`JIM_STORAGE_NOT_READY`, saved after);
- the library (declares `samples` now) lists and plays as before; a pushed module declaring `motion` reads the tilt;
- the stack's second page at the panel's rate while orange scrolls it.

**Not done: the tempo-following measurement** (the arp, endless, the lfo and the delay against a click-like sound at
two tempos, E269's open point). It needs a recording and an onset count of its own; left for the next unit session.

## E276: No grants: a module has what its manifest declares, privileges included; no storage limits (2026-12-09, grants lane)

Three decisions of the owner's, the same day, each removing something E237, E270 and E273 built. Simulator and
Blackfin simulator only: **nothing here was run on the unit.**

**The decisions**
1. Capabilities: "just asking for the grant in the manifest file is good enough. I don't think I need to manually
   grant it when I install ... a little bit too much security for a casual user to worry about."
2. Privileges: "I actually think that privileged should also just be in the manifest. I think it's totally fine. For
   the user to read that in a description of the module before they download and install it ... only request
   privilege access if you absolutely need to, I think it should be treated just like grants and just be privileged:
   true. But [as] in Docker, it should be highly advised against if you don't need it." The written reason is
   optional: "I trust the module developers and the discerning people who install these things."
3. Storage: "let's just not set storage limits unless it becomes a problem. Just drop that whole idea."

**Removed**
- The grants file: `core/os/src/privilege.c` and `.h`. `system/privileged` is neither read nor written; one already
  on a unit is left where it is (`tests/ui/privileges.jss` puts one there and finds it unchanged).
- In the loader (`modules.c`): the Asked mask and its stripping, `seed_grant`, the pushed copy's grant, the ask and
  its answer, loading again when a grant came or went. A file's header says it all: requests bit 0 is privileged
  (`JIM_MODFILE_PRIVILEGED`), bits 8-31 its capabilities.
- The question on the unit (`os.c`'s privilege page) and its golden.
- USB request 15's values 0x7E58 (privileged) and 0x7E59 (granted capabilities): `os_main.c` takes 0x7E57 with 8
  bytes and nothing else.
- `jimos module grant`, `revoke`, `install --privileged | --grant`, `push --privileged | --grant`: each now ends
  with status 2 and a line saying it is gone and why. The simulator's `module load PATH privileged | grant ...` and
  `privileges ask`.
- Storage: the file size (32 KB), the file count (32), the quota (256 KB), the ration of writes (16, then one every
  4 s) and their codes `JIM_STORAGE_TOO_BIG`, `_FULL`, `_TOO_OFTEN` (their numbers are retired, not reused). The
  state's `quota` is `free_bytes`: the storage's own free space.

**What remains, and what checks it**
- A module's services are the ones it declares; any other is null (`tests/test_services.c`: every table, declared
  and not).
- A request from an isolated module is taken only if its file declares the capability, forged or not: a storage
  request written into the call's queue by a module without `storage`, with no storage on the platform, or with an
  id that can't be a folder, is refused; a forged safe-area request is held to the core's floor (half the screen).
- The storage's fence: the folder is the core's (`data/<id>/`), a name is the store's rule and 24 characters (a
  slash, `..`, a leading dot, an empty name: refused, `tests/test_modstore.c`), an isolated module's pointer and
  length must lie in its own memory (read and write, one byte over: refused), requests only from `idle()` and
  `background()`, two a callback, a read 8192 bytes. A 300 KB file is written and read back in the test.
- **Writing in pieces was not built.** The store's write is whole and atomic (`jim_hal_store_write`), and an append
  needs the platform's store changed (`platform/op1`, the NAND driver's side: another lane's, and S3's ground). A
  write is one request with no cap, so a file is as big as the memory the module holds it in.
- A module whose kind or flags can't run isolated and whose manifest doesn't say privileged is refused: "a utility's
  state is the core's" and "it can't run isolated: it needs "privileged": true in its module.json"
  (`privileges.jss`, with `status` 9.0.0 built without it). `check_modules.py` fails the same in the tree.
- A module that declares it and could run isolated loads privileged, and `jimos module check` and `mkjmod` warn
  without failing (`drive` 4.0.0 in `privileges.jss`; `tools/test_module_declares.py`).
- The tools print what a file declares before anything goes to the unit: "PRIVILEGED: runs outside isolation:
  <reason>" first, then `storage` ("files in data/<id>/, with no limit of size (it can fill the drive)") and
  `screen-set`. `list` has a "declares" column.
- The stack's second page (now "runs"; the stack is 1.2.0): "privileged", "isolated", or the names of what it
  declares of `storage` and `screen-set`. Golden `stack-runs.png`, looked at: every default synth and effect
  "isolated", keep "storage", the seven below "privileged".

**The default set, isolated.** Until now the seeder granted every default module privileges, so the set had never
run isolated as a whole. Now only those that must declare it: tape, mixer, recorder, safearea, stack, status (their
kinds: ADR 0019, point 8) and **library** (below). Each has a `privileged_reason`. Every other default module ships
and runs isolated. Running the 76 sessions that way found:

| What | Cause | What was done |
|---|---|---|
| `radio_isolated`, `services_isolated`: a module replaced by another version of itself stopped | the simulator opens a host library by its content: two "versions" with the same code were one library and one descriptor, so closing the old one's isolation closed the new one's | `platform/sim/main.c`: a private copy when the same content is already loaded. The simulator's own; not the unit's |
| `filter`, `opto`, `moon`: the picture cut at its rectangle | isolated, a `visual` is clipped to the rectangle it is handed; privileged, nothing clips it, and these draw a line's width past it | `jim_isolated_visual` clips to the picture's strip (the margin around it, down to the blocks' gap). Still inside the module's area |
| `filter-low`, `-high`, `-resonant`, `-envelope` goldens | after that, one row differs (y 68): the curve's last row no longer overdraws the blocks' top line | goldens updated and looked at: the line is whole now. The only goldens that changed for running isolated |
| `drumsampler`, `drumsampler_cut`: no controls | `jim_isolated_controls` checks the answer against the module's block, which the host doesn't have (and a pointer doesn't fit its 32-bit return there) | on the host it calls directly. The unit's path is unchanged and unchecked here |
| `library`, `library_preview`, `sampler_input`, `m5_pages`: the library's page empty | the library lists and reads samples while it draws and expects the answer at once; isolated, the samples service answers after the call (E272) | **library declares privileged**, with that as its reason. `jimos module check` warns about it. Open work: make it wait for the answer, then drop the line |
| `services_isolated`: "by module 3" is 4 | the modules' order in the table changed | the session's expectation |

No audio golden hash changed (the modules' own tests and the 147 host tests).

**What it costs: measured before, now what ships** (the unit; none measured again here)
- an empty isolated call: 589 cycles from the main loop; from the audio path 617 at best, 805 mean (E253);
- a gain over 128 frames: 1 460-2 950 isolated against 780-880 direct (E236);
- a miss on a third page of its own: about 170 cycles (E267); the reverb isolated 90-91 per mille, 111 with its bulk
  in small pages; the eq 16-17 (E267);
- an empty `draw()`: 4 000; twenty fills, texts and strokes 167 500 against 138 700 (E236); the FM page's frame
  577-583 us against 442-448 us, its audio 13 per mille against 5 (E236);
- memory (E235, E252, docs/memory.md): six 1 MB pages for every isolated module together, and eight isolated
  default modules want one (belt, delay, drumsampler, fabric, halo, moon, reverb, sampler; library, the ninth, is
  privileged).
  More than six placed at once: the next gets up to 64 KB in small pages, at a miss a page. E252 placed and played
  all ten synths isolated on the unit; a whole song's set isolated has not been tried.

**Tests:** `./jimos test` 76 of 76; `scripts/check.sh` passed (147 host tests; the stack's worst case 3672 of 4080,
408 free, margin 400: unchanged); `scripts/check.sh --device` passed (the Blackfin simulator's tests and benchmark).

**To check on the unit, at the next RAM run** (`jimos-os-nostore`, as E275)
- the default set loads from the image with seven "privileged" and the rest "isolated" (`jimos module list --target
  device`), and plays: each synth, an effect on it, the drum sampler's controls (the path the host doesn't take),
  the filter's, opto's and moon's pictures whole;
- the load meter with a full set isolated against E275's privileged figures, and the display's rate on a heavy page;
- more than six big-bulk modules placed at once: what the seventh gets and how it sounds;
- `jimos module push modules/keep --target device`: isolated, `storage` declared, and without a storage its line
  "no storage here: the trim isn't kept";
- request 15 with 0x7E58 or 0x7E59 is refused (an older tool's `push --privileged`);
- the stack's second page.

With the storage, after a release is installed: keep's trim kept across a restart; an old `system/privileged` left
as it was; the six newly privileged manifests replacing their seeded files at the same version (ADR 0018's rule);
how long a large write holds the main loop, and what a full storage answers.

## E277: Power on the USB cable, read from the USB controller (2026-12-09, usbpower lane)

The owner: "love the idea of the USB power reading and that being part of the power service ... you should build it."
E244's `usb` was inferred from a computer's starts of frame or the battery charging, so a wall charger with a full
battery read 0 with the cable in. Now it is read. One new register read, no write, no pin, no I2C traffic.

**What the manuals say.**
- **The processor's USB controller reads the cable's power wire itself.** `USB_OTG_DEV_CTL` (0xFFC03900, HRM rev 1.2
  pA-28; Figure 26-60, p26-132): bits 4-3, VBUS1-0, "read-only bits that encode the current VBUS level" (p26-133):
  00 below session end, 01 above it, 10 above session valid, 11 above VBUS valid. The level comes from the on-chip
  PHY's "VBUS and USB_ID level detection" (p26-53) on the USB_VBUS ball (the BF52x data sheet's pin table, Rev. D p24:
  an input but for the session request protocol's pulse, which only a write of SESSION starts).
- **It needs no session and no write.** As the 'B' device the controller sets SESSION itself when VBUS rises above
  session valid and clears it when it falls below (p26-79, "Detecting Activity"); the level bits are the PHY's
  comparators whatever the session. The PHY must be out of reset: GLOBAL_ENA in `USB_GLOBAL_CTL` (p26-96), which
  `jim_op1_usb_start` has set since E30. The hibernate section (p26-82) names the same bits as the way to see that no
  session is valid.
- **Nothing else on the board can be read for it.** The power manager (LTC3576, 0x09) is a "receive-only" I2C device
  (its data sheet, rev B, p27): it has no status to read; its CHRG and ACPR pins (p15) report charging and a wall
  adapter on WALL, and nobody knows where, or whether, they are wired here (reading one would need a pin identified
  first). The gauge (LTC2941, 0x64) reports charge alerts, a low battery and its own undervoltage (status register A,
  rev C, p8): nothing about the input. So the VBUS level is the only source, and it is a plain read.
- **The safety rules:** SAFETY.md and `tools/check_safety.py` restrict the OTP, NAND, I2C and panel/pin registers;
  the USB controller's are not among them, so no read entry and no change to either file. The register is never
  written (JimOS is never the 'A' device and never asks for a session).

**Built.**
- `jim_op1_usb_vbus()` (`platform/op1/src/usb.c`): one read of `USB_OTG_DEV_CTL`, the level 0-3; -1 while GLOBAL_ENA
  is clear (the PHY in reset: p26-96 calls the controller's behaviour undefined then).
- `jim_hal_usb_power()` now answers bits: `JIM_HAL_USB_POWER` (the cable carries power) and `JIM_HAL_USB_COMPUTER` (a
  computer is talking: E244's starts of frame); 0 no power; -1 can't tell. On the OP-1: power is level 3 ("above VBUS
  valid", 4.4 V or more by the on-the-go supplement), or a computer talking (it can't without power); looked at ten
  times a second at most. **The fallback** to E244's inference is kept in two places only: the platform answers -1
  before the controller is started (never in `jimos-os`, where USB starts before the first pass), and the core still
  counts a charging battery as cable power (a charger sagging under 4.4 V but above the power manager's 4.3 V lockout,
  its data sheet p3, would charge and read level 2; and the gauge's "charging" lags a pulled cable by up to 8 s, so
  `charging` never shows without `usb`).
- **The service:** `usb` now means "the USB cable carries power", whoever supplies it. One field added at the end of
  `jim_power_status`: `computer`, 1 while a computer talks on the cable (0 for a charger, and for a computer asleep).
  Worth having because the two differ exactly where a module would care (a charger: stay as you are; a computer: the
  disk, MIDI, audio may come), and the platform already knew. `JIM_SIGNAL_POWER` is low | usb << 1 | computer << 2:
  it moves when either changes.
- **The simulator:** `usb power|computer|off|none` (`none`, the start: can't tell, charging alone says so, as before).
  Session `tests/ui/power_usb.jss`; `tests/test_services.c` and the status module's test cover the states.
- **The status utility** (1.2.0): the battery row says `usb: power` or `usb: computer` after the percent and
  `charging`; nothing when no cable power.
- **The log** (the unit): a line whenever the raw register or the answer changes:
  `power: usb: dev_ctl 0x0099 vbus 3 frames yes: cable power, a computer`.

**On the unit** (a RAM run of `jimos-os-nostore.ldr`, the gate passed; the status utility pushed `--privileged`;
nothing installed, nothing written to the storage), the computer's cable in, the battery full:
- at the first pass: `power: usb: dev_ctl 0x0099 vbus 3 frames no: cable power, no computer` (no frame counted yet);
- at 1 s: `power: usb: dev_ctl 0x0099 vbus 3 frames yes: cable power, a computer`; no further line in 65 s (the
  reading doesn't flap; 7,570 starts of frame a second, high speed);
- 0x0099 is B_DEVICE | VBUS 11 | SESSION, HOST_MODE 0: exactly the manual's peripheral with a valid session;
- the gauge: `status 80 control E0 count FFFF 0 ~100%`, not charging: E244 would have said "on usb" here only because
  of the computer's frames;
- the status page: `battery  100 %  usb: computer`. Audio late 0, the display 42 frames a second, as before.

**Not checked: every state without the computer.** The agent can't pull the cable. That USB_VBUS is wired to the
connector (and not to a rail that is always up) is likely, not proven: the controller would hold no session
without it, and the power manager's own 5 V output on VBUS is off (0x09 0x01 0xFE, E54). **For the owner** (two
minutes, and it settles it):
1. With the computer: `./jimos run build/bfin-sim/platform/op1/jimos-os-nostore.ldr`, then
   `./jimos module push modules/status --privileged --target device`; on the unit shift + help, utilities, status.
   The battery row: `N %  usb: computer` (with `charging` before it if it charges).
2. **Pull the cable** (the unit runs on from its battery; the image stays in RAM). Within a second or two the row
   should read `N %` alone (after `charging  usb: power` for up to 8 s if it was charging: the gauge's next read).
   Expected in the log: `vbus` falling 3 to 0, ending `dev_ctl 0x0080 vbus 0 frames no: no cable power` (0x0080 is
   the register's reset value; 0x0000 would be as good). **If the row keeps `usb: power` with no cable for more than
   ten seconds, the ball isn't the connector's power wire: tell the agent; the reading must go back to E244's.**
3. **A wall charger, the battery full:** `100 %  usb: power` (the case E244 got wrong). Log:
   `dev_ctl 0x0099 vbus 3 frames no: cable power, no computer` (0x0098 or 0x0018 would do: only the level matters).
   If the row shows nothing, look for `vbus 2` in the log: that charger sags below 4.4 V under the unit's load.
4. **A wall charger, the battery not full:** `N %  charging  usb: power` (`charging` up to 16 s after the cable).
5. The computer's cable back in: `usb: computer` within a second; `./jimos log --target device --once` then shows
   each change with its time (the ring holds about eight minutes).
The row is on the screen throughout: steps 2 to 4 need no computer.

## E278: Setting the clock: the write, the `time-set` service, `jimos clock`, the clock page (2026-12-09, clock lane)

The owner: "Yeah, I'm totally fine with the exception to just do the normal way of setting the clock", and "have a
general setting called set clock and the user can run it on their own and we'll build a little UI in to change it as
well." E84 found the unit's clock running and wrong (2029 when it was 2026), and E245's `time` service could only say
so. Now it can be set: by a command the owner runs, and on a page on the unit. Nothing sets it by itself.

**What the manual says** (HRM rev 1.2, chapter 14; the registers in Table A-5, pA-6).
- **The time is one register.** `RTC_STAT` (0xFFC00300; Figure 14-4, p14-20): days in bits 31-17, hours 16-12,
  minutes 11-6, seconds 5-0. 32-bit access only (p14-13). Days count from a day the software chooses: 2010-01-01
  here (E84), so the 15 bits end at 2099-09-18.
- **A write lands on the clock's own tick** ("Register Writes", p14-8 to 14-9): the value goes to the 1 Hz domain at
  the next tick. Bit 14 of `RTC_ISTAT` (0xFFC00308; Figure 14-6, p14-21) is write-pending while it waits; bit 15,
  write-complete, is write-1-to-clear. Don't write a register again, or trust a read of it, while its write is
  pending. A reset before the tick drops the write.
- **"Write Latency"** (p14-9): post the write just after a tick and it lands at the next; the hardware then counts
  from the value written, so the value must be the time one second on.
- **Reads have no latency** (p14-10): `RTC_STAT` reads the running value at once.
- **The prescaler** (`RTC_PREN`, 0xFFC00314; p14-5 to 14-6): bit 0 on makes the 1 Hz tick from the 32.768 kHz
  crystal; off, the clock doesn't count and no write ever lands. The first write after power-up must be this one,
  and it is synchronized like any other.
- **The anomaly list** has no entry for the RTC.
- **What other firmware does:** the unit's first firmware reads `RTC_STAT` and writes `RTC_PREN` = 1 (E84); no write
  of `RTC_STAT` was ever seen. So S4's evidence rule had nothing to cite: the owner's exception, SAFETY.md S11, in its
  own commit, stands on the manual alone.

**The write** (`platform/op1/src/rtc.c`, the only file that may: `tools/check_safety.py`'s rule S11).
- `jim_rtc_set()` only takes the request; `jim_rtc_poll()` carries it out over later main-loop passes. Nothing waits
  in place, no interrupt, no RTC flag: the tick is seen as `RTC_STAT` changing, the landing as write-pending falling.
- The steps: if `RTC_PREN` reads 0 (and nothing is pending), write 1 and wait for it to read 1 (0.5 s at most); wait
  for `RTC_STAT` to change (1.5 s at most), which is "just after a tick"; write `RTC_STAT` = the time asked plus the
  whole seconds since it was asked, rounded; wait for write-pending to fall (2.5 s at most); read back, and accept a
  value 1 to 3 s past the one written. Any deadline missed or a read-back elsewhere: "set failed: ..." in the log,
  the clock as it was.
- Written: `RTC_STAT`, and `RTC_PREN` = 1 only as that first step. Read: those and `RTC_ISTAT`. Never touched:
  `RTC_ALARM`, `RTC_SWCNT`, `RTC_ICTL` (no alarm, no stopwatch, no wake-up); `RTC_ISTAT` is never written (the
  write-complete flag is left alone: nothing reads it).
- Right to about half a second: the request lands on a whole tick, and the seconds waited are rounded.
- `set` (the `time` state) stays E245's test, the year 2011 to 2099 with the prescaler on: a clock set through
  JimOS is always in that range, and no file has to remember it.

**The service** (ADR 0020; docs/modules.md, "The services").

| Service | Capability | State | Requests |
|---|---|---|---|
| `config->time_set` | `time-set` (0x200000 in the requests word) | none (`time`'s) | `jim_time_set(set, year, month, day, hour, minute, second)`: 0 asked, -1 refused |

- Null without the capability, and on a platform with no clock. Declared is given (E276); it is among the
  capabilities that change the unit for everyone (`JIM_MODFILE_CAPS_CHANGING`), which the tools name at install.
- The path is screen-set's: the table posts the host action `JIM_ACTION_HOST_TIME_SET` with the date packed as
  `RTC_STAT`'s own word (`jim/date.h`: six fields don't fit an action otherwise); the reducer refuses a word that
  isn't a real date from 2011-01-01 to 2099-09-18; the audio path hands it to the main loop; `services.c` asks the
  platform (`jim_hal_clock_set`: accepted, pending, failed) and, while one set is still landing, holds the next and
  adds the seconds it waited. When it lands the clock is read at once, so the `time` state and `JIM_SIGNAL_TIME`
  follow within the pass. An isolated module's request goes through its call's queue, as every service's.
- `jim_os_clock_set()` is the same request for the platform's own asker (the USB command below).

**The command** (`tools/jimos.py`; SAFETY.md S5's fifth developer command).
- `jimos clock [--target device|emu|sim]`: the unit's date and time, read at its tick edge, beside the computer's,
  and the difference. Reads only (USB request 16, device to host, 8 bytes).
- `jimos clock set ["YYYY-MM-DD HH:MM:SS"]`: sets it (request 16, host to device, value 0x7E57, 7 bytes; the unit
  stalls a date the core would refuse). Without a time: this computer's local time, sent at its next whole second.
  It waits for the landing, reads back, and exits 1 if the unit is more than 2 s from what was asked.
- The unit keeps local time as given: it has no zone and no daylight saving. Nothing else sets the clock: not `run`,
  not `log`, not a start.

**The page** (`modules/clock`, org.jimos.clock 1.0.0, a utility in the default set: settings, utilities, clock).
- The weekday, the date and the time, large, each part in its encoder's colour. The OP-1 guide's own mapping for its
  clock (v2.2, 11.2): blue the month (carrying into the year; shift + blue the year, 2011 to 2098), green the day,
  white the hour, orange the minute.
- A turn makes a new time that stands still, its seconds at 00, underlined, with "not set yet: the clock reads
  HH:MM:SS" under it and the orange click's mark "sets it". An orange click sets it; the page says "setting the
  clock" until the clock reads it, then "set". A blue click (back) or a mode key without the orange click changes
  nothing.
- Help is the named controls: "blue turn: month | shift: year", "green turn: day", "white turn: hour", "orange
  turn: minute", "orange click: set clock".
- Simulator: `clock show`, `clock set YYYY-MM-DD HH:MM:SS`; session `tests/ui/clock.jss` (four goldens); the module's
  own test `modules/clock/tests/test_clock_page.c`; `tests/test_services.c` and `tests/test_state.c` (the date
  arithmetic over all 32,768 days) for the service.

**On the unit** (RAM runs of `jimos-os.ldr`, the gate passed; the image's seed wrote `modules/org.jimos.clock.jmod`
to the storage as it does every default module; nothing installed).
- **Before:** `rtc: day 7111 07:50:29, prescaler on (as a date: 2029-06-21)`; `jimos clock`: "the unit is 924 days
  14 h 10 min ahead of the computer".
- **`jimos clock set`:** asked at 61.751 s (`time: the clock set to 2026-12-09 17:41:18`), landed at 63.655 s
  (`rtc: set`, `rtc: day 6186 17:41:20`): 1.9 s. Read back: "the unit is 0.08 s ahead of the computer".
- **Drift:** 0.09 s ahead 4 min 22 s later: none measurable in that time.
- **A restart** (the image run from RAM again, through the watchdog and TE-BOOT): the first line of the new start,
  `rtc: day 6186 17:46:03, prescaler on`; 0.09 s ahead. The time is kept.
- **The page:** opened by keys over USB; turned to 2026-12-10 18:49 (the screen: the new time underlined, "not set
  yet: the clock reads 17:46:35"); left with a blue click: the clock unchanged (0.09 s ahead). Turned again and
  the orange click: `time: the clock set to 2026-12-10 18:49:00` at 42.130 s, `rtc: set` at 43.704 s reading
  18:49:02; the page "setting the clock", then "set"; `jimos clock` read 2026-12-10 18:49:03.
- **Audio:** late 0 in every 10 s line across the three sets; the main stack's least free bytes unchanged by a set
  (1520 before and after). Nothing in the log but the lines above.
- **A date that isn't one** (`jimos clock set "2027-02-30 10:00:00"`): refused by the tool, nothing sent.
- **Left set to the right time:** `jimos clock set` again, "the unit is 0.10 s ahead of the computer".
- **Seen on the way, not this work's:** the unit's storage holds a mixer file built for module ABI 7
  (`modules/org.jimos.mixer.jmod refused: built for another JimOS`); the seed keeps a file it didn't write.

**Not checked** (the agent can't do these; for the owner).
1. **Power off and on.** Switch the unit off for a minute, on again, then `./jimos clock --target device` (with any
   JimOS image from this commit on running): the unit should be within a second of the computer. The RTC has its own
   supply pin and crystal, and E84 found it counting across power-offs, so this is expected to hold.
2. **A day later:** `./jimos clock --target device` again. The difference is the crystal's drift (tens of ppm would
   be a few seconds a day). `./jimos clock set --target device` puts it right.
3. **The page by hand:** shift + help, utilities, clock; turn each encoder; orange click; the time counts on from
   the one set.
4. **The prescaler step was never run:** this unit's `RTC_PREN` reads 1 at every start, so the write of 1 (the
   path for a clock that lost its supply: the battery fully drained) is by the manual only. If the clock ever reads
   2010 with "prescaler off" in the log, `jimos clock set` takes that path: expect `rtc: set` about a second later
   than usual, or "set failed: the prescaler didn't come on" (tell the agent).
## E285: The tracks and album services: the tape, the mixer and the recorder isolated (2026-12-09, tracks lane)

**Question.** The tape, the mixer and the recorder were the last three kinds that had to run privileged, for three
reasons `jim_isolate_unsupported` gave: the eight-argument `process_tracks` (an isolated call carries six), the
live load (`JIM_FLAG_LIVE_LOAD`), and the album's ring (`JIM_FLAG_ALBUM`, `config.album` a pointer into the core).
Can all three reach what they need through services (ADR 0020) and run isolated, with the same bits out?

**What was built.**
- **`tracks`** (capability `tracks`, `jim_tracks_service`): its state says how many tracks there are and, for the
  block being made, which buffers hold them (`count`, `lent`, `track[JIM_TRACKS_MAX = 16]`). The multitrack writes
  them, the mixer reads them, both in their plain `process()`: `process_tracks` is gone from the descriptor (276 bytes,
  18 function fields), and `JIM_FLAG_TRACKS` with it. `lent` is 0 when no mixer mixes: the tape then sums its tracks
  into the live sound as before.
- **`album`** (capability `album`, `jim_album_service`): the ring's window and what is saved as state
  (`jim_album_status`); `JIM_FLAG_ALBUM` gone. The ring itself stays the recorder's bulk (`bulk_recording`,
  `bulk_used`, `bulk_wanted`).
- **The live load** is what a tape and a mixer are (`jim_os_live_loadable`: the kind and a `load`): the flag is gone.
- **Isolated.** A multitrack's track buffers are lent in its call's exchange (the context page, DCPLB entry 13: after
  the two sound buffers, 8 x 64 words), and the core copies them to its own L1 buffers after the call; the mixer reads
  those where they are (the core's memory is readable in user mode, never writable). A role's big share (the
  multitrack's 27 MB, the album's 6 MB) is lent to the isolated module holding the role (`jim_isolate_lend`, the
  platform's `lend`: E286) rather than given again from the arena.
- The three manifests declare `tracks` / `album` and no longer `"privileged": true`; `mkjmod`'s kinds that need
  privileges: the utility alone.

**Results** (host tests, the 77 simulator sessions, `scripts/check.sh --device`: all pass).
- Golden hashes unchanged: the tape's, the mixer's (0x18961c15), the recorder's, every session's sound.
  `test_mixer` now mixes at most 16 tracks (it tried 19: more than the service lends).
- Blackfin simulator cycles a 64-frame block (an instruction-level estimate; privileged calls, since the simulator
  has no user mode):

  | | before | after |
  |---|---|---|
  | tape, stopped | 6207 | 6046 |
  | tape, playing | 66487 | 62468 |
  | tape, playing, its tracks lent (was `process_tracks`) | 77266 | 69218 |
  | tape, recording | 88583 | 84884 |
  | mixer, defaults / levels and pans / gains moving | 5413 / 8634 / 10914 | 5373 / 8610 / 10817 |
  | recorder, recording / playing | 5637 / 3621 | 5637 / 3621 |
  | core audio, one / two channels / two and the input | 4744 / 6431 / 7804 | 4768 / 6463 / 7836 |

  The tape's gain is the compiler's (one `process` instead of two inlined copies of the per-sample work laid out
  apart); the core's 24 to 32 cycles are the service state set each block.
- The tape's `handle_event` needs 276 bytes of stack, exactly a module's limit: the new pointer went at the end of
  its state so the fields before keep their offsets (in the middle, the compiler's frame grew to 280).
- The worst-case stack: 3668 of 4080 bytes, 412 free (was 408).

## E286: Memory lent to an isolated module: the rotation's pages user-writable for its calls (2026-12-09, tracks lane)

**Question.** An isolated tape needs tens of MB it may write; the arena has 8 MB for everyone. How is the multitrack's
own 27 MB (and the album's ring) given to an isolated module, with how many data CPLBs?

**The manual** (PRM rev 2.2): a data CPLB's page is 1 KB, 4 KB, 1 MB or 4 MB, aligned to its size (p6-54); its
descriptor has separate bits for user reads, user writes and supervisor writes (CPLB_USER_RD, CPLB_USER_WR,
CPLB_SUPV_WR: Figure 6-24, p6-63); a user-mode write to a valid page without CPLB_USER_WR is a protection violation
(EXCAUSE 0x23, Table 4-13 p4-43), a different exception from a miss (0x26); two valid entries must never cover one
address (0x27). p6-31 has descriptors changed with the CPLBs disabled; JimOS has changed single entries with them on
since E156 (the entry invalid while its address changes, interrupts off, SSYNC after), proven on the unit there.

**What was built.** Nothing new is mapped. The core's big memory is already in the rotation (entries 2-11, 4 MB
pages, user-readable). The whole 4 MB pages inside what a module is lent (`jim_op1_isolate_lend`: a domain's
`lent_lo`, `lent_hi`) get CPLB_USER_WR while a call of that domain is the one being made:
- `lend_set` (isolate.c, L1, about 100 bytes compiled for size; 598 as -O3 unrolled it) at each call's start: if the range differs from the
  last call's, it rewrites the permission bit of the rotation's valid entries (ten reads, a write for each that
  changes; the address never changes, so no overlap can arise) with interrupts off;
- the miss handler (crash_entry.S) sets the bit when it maps a page inside the range (8 instructions on the
  rotation's path, none on the others);
- a main-loop call the audio path preempts gets its range back when the audio path's call ends.
A page with anything of the core's in it is never lent (the write-back page, .persist, the code, the arena).

**The data CPLBs of a call** (16 entries: 0 L1, 1 the core's page, 2-11 the rotation, 12 the core's arena view,
13 the call's context page, 14-15 two of the module's pages):
- the tape: its context page (13: the user stack, the sound in and out and the eight track buffers: the call's queue,
  288 bytes, then 2 + 8 buffers of 64 words, 2560 bytes, of its 3072: a block is one call, up to 69 frames); its state, 5560 bytes in two 4 KB pages (14 and 15, both always in: no miss);
  its tape memory through the rotation, as when privileged: 24 MB is six 4 MB pages of the ten entries;
- the mixer: its context page and one state page; the tracks read from the core's L1 buffers (entry 0);
- the recorder: its context page, one state page, the ring's one 4 MB page in the rotation.
No call needs an entry that isn't there.

**What is lent on the unit.**
- The multitrack's share is 0x00100000 to 0x01C00000 (27 MB); the whole pages inside are 0x00400000 to 0x01C00000:
  **24 MB isolated against 27 MB privileged** (the tape's pool: about 4.7 against 5.3 track-minutes). The 3 MB below
  4 MB stay unused by an isolated tape. Getting them back needs the bulk to start on a 4 MB boundary (the first MB
  holds nothing of the bulk: op1.ld), not built.
- The album's share is now a region of its own, .slow's last 6 MB (0x03600000 to 0x03C00000; op1.ld sorts .slow so:
  the storage's index and queue first, the shared pool, the album): the 4 MB page at 0x03800000 is whole inside it.
  **The ring is 4 MB isolated (23.8 s of stereo) against 6 MB privileged (35 s)**; sides longer than the ring stream
  to the storage past it either way. The shared pool keeps its 5.44 MB in one piece.

**Results.** `scripts/check.sh` and `--device` pass; L1 code 46312 of 49152 bytes (was 45234 at the last check here:
`lend_set`, the multitrack's call, the miss handler's 24 bytes). On the unit: E290.

## E288: Utilities isolated: no kind needs privileges (2026-12-09, tracks lane)

**Question** (the owner, of the clock page: "clock being privileged is a big ol' hack"). The clock only uses
services, and had to declare `"privileged": true` for one reason: `jim_isolate_unsupported`'s "a utility's state is
the core's". What does a utility need to run isolated?

**What "the core's" meant.** Three things, all in the shell (`core/os/src/os.c`) and the system service:
- its state was a 4 KB array of the shell's, zeroed each time its page opened: memory an isolated module can't write;
- the system service gave a utility `installed`, pointers to every module's descriptor, and `module()`, which read
  the core's record of one: an isolated module can't read another module's file (its descriptor's strings are in
  that module's block), so `jim_services_isolated` took the list away, and the stack showed nothing;
- nothing else: its callbacks (init, the shown event, turns and taps, idle, animating, draw) already go through the
  same calls as any module's, which run isolated when the module is; a whole-screen utility's drawing is a list
  checked against the whole canvas, as an instrument's page is.

**What was built.**
- An isolated utility's state is its own memory (`jim_isolate_state`), taken when its page opens, zeroed, and given
  back when it closes; a privileged one's (and any on a platform that isolates nothing) is the shell's array as
  before. Its config goes through `jim_isolate_config` as a placed module's does: its requests (`screen-set`,
  `time-set`, the log) leave its calls in the call's queue.
- The system service's `installed` is a table of copies the core makes each time a utility is given the service:
  `jim_system_installed` (name, cut to 24 characters; kind; flags; state size; how it runs: built in, isolated,
  privileged; what it declares and what of that changes the unit). No pointer into another module's file. `module()`
  is gone; `capability()` (a bit's name, from the core's constants) stays. The same table isolated and privileged.
- `jim_isolate_unsupported` names no kind; `mkjmod.py`'s `PRIVILEGED_KINDS` is empty: a manifest that declares
  `"privileged": true` is warned about whatever its kind. The clock, the status page, the stack and the safe-area
  finder no longer declare it.

**A bug isolation found.** On the unit the stack was stopped ("read outside its memory") when thirty detents were
turned at once. Its list of things to draw held `MODS + MAX_CUBES + 4` items and two of its three pushes weren't
bounded: with every tower letting go together it wrote past the array into the statics after it, then read a tower
index from there (251) and the state's bytes that far out, across the end of its page. Privileged, nobody had
noticed. The list now holds every tower's most (`MODS * MAX_CUBES`) and every push is bounded. Its statics grew
from 7.4 KB to 14.1 KB (four small pages).

**Results.** Host tests, the 78 sessions and `scripts/check.sh` pass; no golden changed. Sessions: `privileges.jss`
(the status page isolated, then the same code under a manifest declaring privileges: the same page),
`stack_runs.jss` (the stack isolated lists every module; the drive pushed as privileged is the one row that says
so; the clock's row says `time-set`), `status.jss`, `safe_finder.jss`, `clock.jss` unchanged but for the word in
the log. On the unit: E290.

**Left privileged in the tree: the library alone** (`modules/library`): it lists and reads the sample library at
once, while it draws; isolated, the samples service answers after the call (two requests a callback), which its
`idle()` doesn't wait for yet. What it takes: its rows filled over several `idle()` calls (the count, then two
entries a call, into its own state), and a sample loaded 8 KB a call (JIM_SAMPLES_READ_MAX; at 42 calls a second
that is 340 KB a second, 3 s for a 1 MB sample, against one 64 KB piece a call now). Not built here.
Built since: E289.

## E289: The library isolated: it waits for the samples service's answer; no module declares privileges (2026-12-09, tracks lane)

**Question.** The sample library's page was the last module in the tree declaring `"privileged": true`: it listed
and read the library at once in `idle()`, and an isolated module is answered after the call (E272: `JIM_ASKED`, two
requests a callback, `samples->state`'s `done` and `result`). Can it wait, and what does waiting cost?

**What was built** (`modules/library/library.c`). With `samples->state` (isolated), `idle()` is a few passes:
- the folder's count; then its rows, two a pass, into rows of their own in its state, shown together once all are
  in (so the list never shows half of one folder and half of another); the cursor moves at once inside the rows
  cached and is clamped to them until the new ones come;
- then the sample, two reads of 8192 bytes (`JIM_SAMPLES_READ_MAX`) a pass. `result` is the last request's, so the
  first piece's last frame is marked before asking: a mark gone says the first was read whole; a mark still there
  says nothing, and the first is asked again alone (the sample's end, the storage not ready, or a frame that is
  the mark's value: one pass more, never a wrong byte);
- an orange click on a folder asks its entry first; a click on a sample still loading waits until it is loaded
  (both ways of running: it used to be dropped);
- `animating` is true while it waits or has something to ask, so the passes come; with nothing to ask, one pass
  rests and the frames stop. The rows are read again when the drive's walk begins or ends.
Answered at once (privileged, or a host with no isolation), `idle()` does what it did, through the same helpers.
The manifest no longer declares privileges: **no module in the tree does**.

**Results.**
- `test_library` gains `test_asked`: a library that answers after the call (two requests a callback, a third
  refused), every answer checked to land in the module's own state or bulk. The same folders, rows, sample bytes
  and sound as answered at once; the storage not ready for three reads; the drive losing a row under it; never a
  third request. The other tests and the golden hash unchanged.
- The 78 sessions pass. `library.jss`, `library_preview.jss` and `sampler_input.jss` wait longer where the library
  is asked something (the simulator makes one main-loop pass a frame). Goldens changed and looked at:
  `library-folder.png` and `library-preview.png` (the playhead elsewhere on the same waveform: the sample starts a
  few passes later), `stack-all.png` (the inputs' tower: the library's state is 1488 bytes).
- **What waiting costs**, at the unit's 42 passes a second: rows 3 to 4 passes after a turn that scrolls them
  (about 0.1 s; the cursor itself at once); a sample at 16 KB a pass, 688 KB a second (7.8 s of sound a second)
  against 64 KB a pass privileged: a 3 s sample in 17 passes (0.4 s) against 5 (0.12 s), the longest (24 s, 2.1 MB)
  in 3.1 s against 0.8 s.
- **Its memory isolated.** Its bulk is 2.1 MB (24 s). Isolated that is the arena's second page whole (4 MB) when
  all four of its 1 MB pages are free, leaving two 1 MB pages for every other isolated module while the library is
  the input; otherwise a 1 MB page (11.9 s, longer samples cut) or less (docs/memory.md). Privileged it came from
  the shared pool (5.44 MB). For the owner: the library could ask 1 MB (11.9 s of preview) and always fit a page.
- On the unit (a push into RAM over `jimos-os-nostore.ldr`, so no storage: the page says "no samples"): loaded
  isolated, its page opened, turned and clicked, not stopped; 9 per mille; the frames stop when it has nothing to
  ask (2 in 10 s); audio late 0. **Not checked on the unit: browsing and loading real samples**, which needs an
  image with the storage.

## E290: On the unit: the tape, the mixer, the recorder and the utilities isolated (2026-12-09, tracks lane)

RAM runs of `jimos-os-nostore.ldr` (the gate passed each time; the storage never mounted, nothing installed,
nothing written to the unit), the default set from the image, every module of it isolated but the library. Then the
same code pushed under manifests declaring `"privileged": true` (copies of the three folders outside the tree), for
the comparison. Input by `jimos do`, numbers from the unit's log (its `cpu: per mille` line, the mean over 10 s of
each module's share of a block's 1.451 ms; 1 per mille is about 580 cycles a block at 400 MHz).

**It works.** All 37 modules load isolated (`loaded org.jimos.tape (image), isolated`, the mixer, the recorder,
the stack, the clock, the safe-area finder). A note recorded on track 1 and played back; a second track overdubbed
while the first plays, both through the mixer; 21 s recorded on the album. The played-back peak is the same isolated
and privileged (40698002, 3FFE8002). **Audio late 0 throughout, the display 42 frames a second**, no module stopped
by its audio path.

**The cost, a block** (per mille of the CPU; measured on the unit, not the simulator):

| | isolated | privileged | more |
|---|---|---|---|
| tape, stopped (its eight tracks lent to the mixer) | 47-48 | 30-31 | 17 |
| tape, one track playing | 123-124 | 108-114 | 10-15 |
| tape, overdubbing a second track | 164-169 | 146 | 18-23 |
| mixer | 22-24 | 11-12 | 11 |
| recorder, idle / recording | 8 / 19 | 2 / 13 | 6 |
| all modules: stopped | 116-118 | 80-81 | 36 |
| all modules: playing | 195-197 | 160-166 | 33 |
| all modules: overdubbing | 265-270 | 222-223 | 45 |
| all modules: the album recording | 153 | 112 | 41 |

So the three isolated cost about 3.5 to 4.5 % of the CPU more than privileged, every block, whatever they do: the
tape's two page windows and its ten buffers copied in and out of the exchange (about 10,000 cycles), the mixer's
call (6,400), the recorder's (3,500). That is more than the simulator's count of the copies (about 3,000 cycles for
768 words) and the 800 cycles of an empty call (E220, E253): the rest is the data cache (the tape's state is
in the arena, SDRAM, where privileged it was in L1's share; the exchange is 2.8 KB more through a 16 KB cache).
Not broken down further here.
Data CPLB misses: about 500 a second isolated (0.7 a block), none privileged.

**The utilities.** The clock page, the safe-area finder (whole screen) and the stack open, draw and take turns
isolated; the stack's second page lists every module "isolated" (the screenshot's rows: tape, mixer, recorder...).
The stack was first stopped by its own bug (E288), found here; fixed, it takes thirty and forty detents at once,
drops to 21 frames a second for the half second everything falls, and is back at 42. With its statics on four
pages and its state on a fifth it takes about 350 data CPLB misses a frame (two windows, E252): about 0.15 ms a
frame, no audio late.

**Not checked on the unit:** a write by an isolated module to a page of the rotation it isn't lent (expected: a
protection violation, the module stopped; `isolatetest` has no case for it yet); the six-minute album side streamed
to the storage with the 4 MB ring (it needs the storage); the tape's 24 MB filled to its end; a main-loop call of
the tape preempted by the audio path while it is lent (the code path is there, `finish()`); the clock set from its
page isolated (the request is the simulator's and `test_services.c`'s; the owner's clock was left alone).
## E279: Types, not flags: a module has one type, its type's settings and its capabilities (2026-12-09, play-style lane)

**The owner (2026-12-09):** flags are "a relic of a time before we came up with the capabilities model". A module has
one type (its `kind`), capabilities, and a few plain settings in `module.json`; no `flags`, no roles (ADR 0020,
section 3). What the core must know before it calls a module travels in the `.jmod` header (from `module.json`,
`tools/mkjmod.py`), never as a C flag.

**Built.**
- Three new types (`jim/module.h`): `drum` (11: the drum channel's instrument, until now a synth with
  `JIM_FLAG_DRUM_ENV`), `synth-play-style` (12) and `drum-play-style` (13: E283). The drum channel takes a `drum`,
  the synth channel a `synth` (`want_kind`); `drumsynth` and `drumsampler` are drums.
- One table of the types in `tools/mkjmod.py` (`TYPES`): what each is, its place and keys, the settings only it may
  set (with defaults), the capabilities it typically declares, what the core calls. `check_modules.py` and `mkjmod`
  refuse a key no module has and a setting of another type, naming the keys the type does have;
  `jimos module info` prints the type's settings with the defaults filled in; docs/modules.md's "The manifest by
  type" is written from the table (`check_modules.py --write-docs`) and `scripts/check.sh` fails when they differ.
- A linked-in module (a host test's: no file, so no header) is declared to the core with what its `module.json`
  says: `jim_os_module_declare(m, JIM_MANIFEST_<FOLDER>)`, the word from the build's `jim/manifest.h`
  (`mkjmod.py manifests`). `jim_os_module_settings` and `jim_os_module_declared` read it as they read a file's.
- The flags of this lane are gone: `JIM_FLAG_DRUM_ENV` (the type `drum`), `JIM_FLAG_EQ` (E280), `JIM_FLAG_INPUT`,
  `JIM_FLAG_INPUT_JACK`, `JIM_FLAG_WHOLE_SCREEN` (E281), `JIM_FLAG_TAIL` (E282), `JIM_FLAG_VOICE` (E283). The
  `flags` field and `JIM_FLAG_TRACKS`, `JIM_FLAG_ALBUM`, `JIM_FLAG_LIVE_LOAD` are the tracks lane's to remove.

**Measured before anything changed** (`bench_os_audio`, simulator cycles: compiled code in L1, no cache or SDRAM
model; a 128-frame block): one channel heard 4744; two 6431; two and the platform's input 7804; the same with a
near-free effect on the silent input channel, skipped: 7874; the same effect with the tail flag, run on silence:
10020. Every engine's and effect's figure was kept for E284's comparison.

## E280: The master bus's place and the effect's settings; shift + a T key is the list for its place (2026-12-09, play-style lane)

**The owner (2026-12-09):** an effect's manifest may say `"master-bus": true` (default false) and `"effect-list":
false` (default true). Master-bus effects are offered for the master bus's place, effect-list ones in the effects
lists; the EQ is a master-bus effect. The mixer key's T2 shows the master bus's module, shift + T2 the list to choose
from; shift + a T key is "the list of modules for this place" wherever a place exists.

**Built.**
- The settings are bits 2 and 3 of the file's requests word (`JIM_MODFILE_MASTER_BUS`, `JIM_MODFILE_NO_EFFECT_LIST`).
- The master bus's place is the master's place 0 (unused until now). It takes only an effect that says
  `master-bus` (`put` refuses any other, with the reason), runs before the master's effects, is filled at start with
  the first installed master-bus effect and is kept with the setup (live.c). `modules/eq/module.json` says
  `"master-bus": true`.
- Mixer mode: T1 the mixer, shift + T1 the mixers; T2 the master bus's effect ("no master bus effect installed" with
  none), shift + T2 the master-bus effects; T3 and T4 as before (shift: the lists). The effects lists offer every
  effect but one that says `"effect-list": false`.
- The key map, after this and E283:

  | Mode | T1 | shift + T1 | T2 | shift + T2 | T3 | shift + T3 | T4 | shift + T4 |
  |---|---|---|---|---|---|---|---|---|
  | synth, drum | the instrument | the sound browser (instruments and sounds) | the play style | the play styles | the effect shown | the effects list | the modulator shown | the modulators list |
  | mixer | the mixer | the mixers | the master bus's effect | the master-bus effects | the master's effect shown | its effects list | its modulator shown | its modulators list |
  | tape | the tape module's own | | | | | | | |

- **The guide (v2.2).** 14.2, "changing a single module" (p. 44): T1 to T4 show the engine, the envelope, the effect
  and the LFO, and shift + T1 changes just the engine: the same idea, which JimOS now has on every T key. Mixer
  (chapter 9): T1 mixer, T2 EQ, T3 master effect (shift + T3 its browser), T4 master out (drive, release): JimOS's T4
  is the master's modulators instead (the owner's earlier choice), and its T3 is a chain, not one effect. What the
  guide does differently and JimOS keeps as the owner chose earlier: shift + tape clears the tape there (here: the
  multitracks list; the tape's erase is shift + stop), shift + mixer is the signal path view there (here: nothing),
  shift + synth or drum recalls the last saved sound there (here: nothing).

**What it costs.** The EQ is now in the master bus's place from the start: flat, 1193 simulator cycles a 32-frame
chunk (0.4 % of the audio time), 624 bytes of fast memory and 12 KB of big memory, whether or not the owner ever
opens it. Bit-transparent while flat (every session's sound and every golden as before). For the owner to decide:
whether the place should start empty instead. The core's own cost of having the place: 23 cycles a block.

**The queue.** The places filled at start are one more, and in the simulator (where the audio is rendered between
the main loop's passes, so nothing drains the queue meanwhile) a session's first command was refused, "busy, try
again". The command queue is 128 there and still 64 on the unit (L1), where `room_for` waits for the audio path.

**Tests.** `test_graph` (`test_master_bus`: what is refused, the order); `tests/ui/m5_pages.jss` (T2, shift + T2,
shift + T1, the EQ still in an effects list). Goldens: `m5-mods-none.png` (the hint's key icon pulses, and the
session reaches it later: 12 pixels).

## E281: The input by capability; no automatic line in; a utility with a draw() has the whole screen (2026-12-09, play-style lane)

- **`JIM_FLAG_INPUT` is the capability `input`.** An instrument (a synth, a drum) whose manifest declares `input`
  hears the platform's input in `process()` (a sampler); `audio.c` keeps a byte a unit (`hears`), set where the
  source is. The samplers declared it already. An input module declares `input` too, for the service: only an
  instrument is given the sound this way.
- **`JIM_FLAG_INPUT_JACK` is gone, and the automatic switch with it** (the owner: "yeah drop the auto switch for line
  in"). A cable into the input jack changes nothing by itself; the input is the one chosen in the inputs list. The
  input service's `cable` still says a cable is in. `tests/ui/jacks.jss` and `status.jss` say so now.
- **`JIM_FLAG_WHOLE_SCREEN` is gone.** A utility with its own `draw()` has the whole screen, the bottom bar's rows
  too; one without is drawn by the core as the kit's blocks (its parameters, `show`, `visual`) under the core's bar.
  `stack` and `status` draw their bar themselves (`jim_ui_bar`, now exported; `stack` declares `power` for the
  battery): their screens are as before but for `stack-all.png` (its own state is 8 bytes bigger: "memory 872 B")
  and `status-system.png` (the fast memory in use: the EQ at the master bus). A new utility with a `draw()` must
  draw its own bar if it wants one (the clock lane's).

## E282: A channel's effects always run (2026-12-09, play-style lane)

**The owner (2026-12-09):** no tail flag; a channel's effects always run. Measure the idle cost before and after.

`channel()` ran a silent channel's inserts only when one had `JIM_FLAG_TAIL`. Now it runs them whenever the channel
has any (over zeroed buffers while its source isn't heard), and returns at once when it has none.

**Measured** (`bench_os_audio`, simulator cycles: compiled code in L1, no cache or SDRAM model; a 128-frame block,
1,161,000 cycles of audio time):

| Case | before | after |
|---|---|---|
| one channel heard | 4744 | 4767 |
| two channels heard | 6431 | 6476 |
| two, and the platform's input (measured, not heard) | 7804 | 7849 |
| the same, a near-free effect on the silent input channel | 7874 (skipped) | 10011 (run) |
| the same, the effect with the tail flag | 10020 (run) | (no such flag) |

- **Idle: +2137 cycles a block (0.18 % of the audio time) for each silent channel that has effects**, the core's own
  work (clearing the buffers, the loop), plus what each effect costs on silence: the same as on sound for most
  (a drive 7269 cycles a 32-frame chunk, a reverb 14016, the EQ with two bands 14233: E284's table). A channel
  without effects costs nothing more. An effect that wants to be cheap on silence must notice the silence itself.
- **Peak: unchanged** but for 45 cycles a block (0.004 %: the master bus's place and the input's byte): a channel
  that sounds ran its effects before too.
- The delay, the reverb, halo, moon and FWFFT lost only the flag: their tails ring as before. A drive or an EQ on
  the input channel now runs while the input isn't monitored, which it didn't.

**Tests.** `test_graph` (`test_input_and_tails`: an insert on the unmonitored input channel runs; none: nothing).

## E283: The play style is the core's state behind a service; its pages are modules (2026-12-09, play-style lane)

**The owner (2026-12-09):** the play style is the core's state behind a service, exactly as the transport; the
instruments read it; the page on T2 is a module of its own type, and the core names no page of its own. ADR 0020,
section 3.

**What was there.** The shell kept two banks (`os.voice`, `os.drum_env`), drew two pages of its own
(`voice_page.c`, `drum_env_page.c`) and sent every setting to the channel's instrument as `JIM_EVENT_VOICE`, to
those with `JIM_FLAG_VOICE` or `JIM_FLAG_DRUM_ENV`, again whenever a new instrument took the channel.

**What is there now.**

- **The state.** `jim_state_work.style[2][16]` (the synth channel's row, the drum channel's), changed only by the
  reducer: `JIM_ACTION_HOST_PLAY_STYLE` (one setting: the channel, the setting and the value in the action's
  word) and `JIM_ACTION_HOST_PLAY_STYLE_ALL` (a whole row the main loop staged: a sound loaded). Published to
  `jim_service_play_style[2]` (L1 data, 40 bytes each) before the chunk, only after a change; `serial` moves on.
  At start each row is the dsp's defaults on the pages' grid of 101, which is what the shell used to send first.
- **The service.** Capability `play-style` (the requests word's 0x800000), `config->play_style`: the state and
  `set(setting, value)`. `jim_services_config` gives a module its own channel's table by its type (a synth and a
  synth play style: the synth's; a drum and a drum play style: the drum's; anything else: null), and
  `jim_services_request` fills the channel in from the asker's type, so no module can ask for the other channel's.
  Isolated, the request goes through the exchange as the transport's do.
- **The instruments** (sine, gears, belt, toad, collage, fabric, sink, hottub, bricks, sampler, drumsynth,
  drumsampler) declare `play-style`, keep a `jim_play_style_reader` and ask `jim_play_style_changed` at the start
  of `handle_event()` and `process()`. On a change: `jim_voices_follow` (new, `jim/dsp/voice.h`: sets each setting
  that differs) or `jim_drum_env_follow`. `JIM_FLAG_VOICE` and `JIM_EVENT_VOICE` are gone (event 7 is unused).
- **The pages** are two modules in the default set, both isolated, both drawn with the UI kit:
  `modules/playstyle` ("voice", type `synth-play-style`) and `modules/drumstyle` ("envelope", type
  `drum-play-style`). They are the old pages' drawing moved, pixel for pixel (the voice goldens didn't change).
  Every parameter is `endless`: a turn arrives as `JIM_EVENT_TURN` and the page asks the service, a detent a step
  of the grid of 101 (play mode: a choice). They keep no setting.
- **The shell.** A channel's play-style page sits at a place of its own in the graph (`JIM_STYLE_PLACE`), filled
  at start with the first installed module of its type. T2 opens it; shift + T2 lists the installed ones (a slot
  list, as the mixers and the master bus). With none installed T2 shows "no play style installed" and the notes
  play with the settings the channel has. For an instrument that doesn't declare `play-style`, T2 shows "no play
  style: <name> plays its own way", and help shows no T2 list. The core draws neither page's settings.
- **Sounds** keep the play style as before (the VOIC and drum-envelope chunks, the same values): saving reads the
  state, loading asks for the whole row (`jim_audio_play_style_all`), retried next pass if the actions' queue is
  full; until the state shows it, reading gives what was asked, so a save straight after a load is right.
- **A host without the core** (the runner, tests, benchmarks): `jim/play_style_host.h`, a play style at the dsp's
  own defaults. The runner gives one to its engine, and a scenario's voice events are
  `JIM_HOST_EVENT_PLAY_STYLE` entries the runner applies to it.

**Two things found on the way.**

- **The stack.** With the full handling in `process()` (the settings, then the engine's own `follow()` of the
  voices' news), four synths' `process` went over a module's 400 bytes (sink 452, belt 428, gears 424; fabric's
  `init` 140 of 136), and the image has 12 bytes to spare above its margin. So `process()` calls
  `jim_voices_follow` alone (40 bytes deep) and `handle_event()` does the rest: a setting never starts a voice
  (a play mode changed lets them all go; a unison voice moved), the voices take those at their next control tick,
  and the news is still there for the next event's `follow()`. Every `process` is back at its old figure (sink
  400, gears 368, belt 384, toad 348, fabric `init` 136).
- **A page that wasn't drawn again.** A synth copied into an empty JimOS left "no synths installed" on screen
  (tests/ui/no_modules.jss): the redraw had come from the voice bank being sent to the new instrument. Now the main
  loop marks the screen when the module on the page changes under it. And a module that shows what shift does
  (`JIM_MKEY_SHIFT`) is told when it missed shift going down or up while a list was over its page.

**Golden audio hashes: none changed.** Every engine's scenario hash and session hash is the same, on the host and in
the Blackfin simulator (`scripts/check.sh --device`), which is the check that a setting read from the state plays
exactly as one sent as an event.

**Goldens changed** (each looked at):

| Golden | Why |
|---|---|
| `shell-synth-help`, `sampler-help`, `drumsynth-help`, `drumsampler-help`, `drumsampler-cut-help` | help's T2 line now has its shift: "2: voice / shift: list" |
| `drum-env-help` | the envelope's help is built from the module's parameter names (attack, middle, release, region) and its note |
| `stack-all`, `stack-synths` | two more modules installed (38); belt's state is 8 bytes bigger (the reader), which its figure rounds to 1.5 KB |
| `status-system` | fast memory free 2.6 KB (was 2.7): the two pages' states and the readers |
| `m5-mods-none` | the same page at another moment of its key icon's burst (the frame clock moved with the frames before it) |
| new: `play-style-mode`, `play-style-list`, `play-style-none`, `play-style-own` | tests/ui/play_style.jss |

**Tests.** `modules/playstyle/tests`, `modules/drumstyle/tests` (the pages against a play-style host: what they
show, their turns asked of the service, nothing asked at an end or for a setting that isn't there);
tests/ui/play_style.jss (the page and its shift layer, a held note dying when sustain goes to 0, the list, the
page's file removed and copied back with the settings unchanged, the sine under a manifest without `play-style`);
the instruments' own tests and `test_drum_env` now set the play style through a host.

**For the unit** (after the merge): T2 in synth and drum mode shows the two pages and they turn; shift + T2 lists
them; a sound saved before this loads with its envelope; the idle load and the audio load with eight gears voices
are what they were (E284).

## E284: What the play-style service costs the audio path (2026-12-09, play-style lane)

**Question.** The instruments now read their play style from the core's state instead of being sent it (E283), and
a channel's effects always run (E282). Is the audio cost what it was?

**Measured** in the Blackfin simulator (`ctest --test-dir build/bfin-sim -R bench_ -V`): simulator cycles, compiled
code in L1 with no cache or SDRAM model, so an estimate of the unit's (E11: compiled L1 code within 1 %). One
32-frame block is 290,249 cycles of audio time at 400 MHz.

Each instrument, the block's mean with its voices sounding (`bench_engine`, `bench_drumsynth`, `bench_sampler`,
`bench_sink_hottub`, `bench_bricks`), before (main at a5f0894) and after:

| Instrument, voices | before | after | more |
|---|---|---|---|
| sine, 8 held | 9100 | 9122 | +22 |
| gears, 8 held | 41169 | 41190 | +21 |
| gears, 8, the worst settings | 71704 | 71725 | +21 |
| sink, 8 held | 47626 | 47648 | +22 |
| hottub, 8 held | 52609 | 52630 | +21 |
| bricks, 8 in a stack | 46953 | 47004 | +51 |
| sampler, 8 | 18677 | 18726 | +49 |
| sampler, idle | 280 | 299 | +19 |
| drumsynth, 8 | 37671 | 37719 | +48 |
| drumsynth, 8, the envelope shaped | 38729 | 38777 | +48 |
| drumsampler, 8 | 16348 | 16367 | +19 |
| drumsampler, 8, the envelope shaped | 17453 | 17472 | +19 |

The core's own path (`bench_os_audio`, a 128-frame block, 1,161,000 cycles):

| Case | before E279 | after E282 | after E283 |
|---|---|---|---|
| one channel heard | 4744 | 4767 | 4773 |
| two channels heard | 6431 | 6476 | 6482 |
| two, and the platform's input | 7804 | 7849 | 7855 |
| the same, a near-free effect on the silent input channel | 7874 (skipped) | 10011 (run) | 10017 |

The effects themselves are unchanged (`bench_effect`: the EQ flat 1193 a 32-frame block, two bands 14233; a drive
7269; a reverb 14016; the same figures as before).

**Result.**

- **Peak: unchanged to within 0.02 %.** An instrument's block costs 19 to 51 cycles more (0.007 to 0.018 % of the
  block): the check of the play style's serial at the start of `process()`, and for some the registers the compiler
  now saves around it. The core's path costs 6 cycles more a 128-frame block (the check whether a play style
  changed, in the reducer's pass). Every audio hash is the same (E283).
- **A change costs once.** The block in which an instrument first reads its play style, or reads a changed one,
  takes about 550 cycles more (sine: its worst block with eight note-ons 16834 before, 17380 after; gears 60118 and
  60665): the settings compared and the voices looked over, once a change, not once a note.
- **Idle.** With no effects on a silent channel nothing is added but the 6 cycles above. A silent channel with
  effects costs 2137 cycles a 128-frame block (0.18 %) plus its effects (E282). The master bus's place now starts
  with the EQ in it (E280): flat, it copies its input, 1193 cycles a 32-frame block (0.41 % of the audio time),
  always.
- **Memory.** L1 code 45,288 of 49,152 bytes (3864 free; +124 for the reducer's two cases, the rest of the service
  is cold, in SDRAM). L1 data A 15,592 of 16,384 (792 free; +72: the two rows in the reducer's work). With the clock's
  time-set (E278) under it after the rebase: code 45,656 (3496 free), data A 15,612 (772 free). The stack's
  worst case is unchanged: 3668 of 4080 bytes, 412 free against a margin of 400; no module's `process` is deeper
  than before (E283).

**Not measured here: the unit.** After the merge, read the idle load and the load with eight gears voices on the
unit (`jimos log --target device`, the load meter) against the last readings; an isolated page's turn (the voice
page asks the service through the exchange) should be checked there too.

## E291: The descriptor has no flags field; forty-eight isolated modules (2026-12-09, play-style lane)

**Question.** With the play-style lane's flags gone (E279 to E284) and the multitrack's (E285), is anything left that
needs `jim_module.flags`, and do the two play-style pages fit beside every other module now that every kind runs
isolated (E288, E289)?

**What was done.** After the rebase onto E285 to E290:

- **The field is removed.** `jim_module` has no `flags` (272 bytes on the unit, 276 before: `tracks` at 156,
  `state_version` at 158; `modfile.c` asserts it, `mkjmod` reads it there). The file header's bytes 40-43, the copy
  of it, are written 0 and no longer read or compared (the header's other offsets stay). `jim_modfile_info`,
  `mkjmod`, `check_modules`, `module_info`, `jimos module info` and a live replacement's "same shape" test
  (audio.c) no longer carry it. Every module file is rebuilt: the descriptor's size changed, and the loader refuses
  the old size.
- **The system service's copies** (`jim_system_installed`, E288) give `settings` in its place: the module's type's
  settings from its manifest (`JIM_SYSTEM_MASTER_BUS`, `JIM_SYSTEM_NO_EFFECT_LIST`, the header's bits), with its
  `kind`. The stack sorts a play-style page with its channel's instruments (`voice` with the synths, `envelope` with
  the drums), not under utilities.
- **`JIM_ISOLATED_MAX` 40 -> 48.** 39 modules ship, all isolated since E289; the sessions that load two more
  (privileges.jss, services_isolated.jss, the scaffold's test) were refused with "too many isolated modules". A
  module placed nowhere holds no memory (E252), so the cost is the tables: eight more records in the core's
  main-loop data and eight more of the platform's domains in SDRAM, and the audio path's lookup by module scans at
  most 48 pointers instead of 40.
- **The clock isolated** (it dropped `privileged` in E288): its own bar (`jim_ui_bar`, the `power` capability) is
  drawn through the draw window as any isolated page's; clock.jss and its four goldens pass unchanged.

**Result.** `scripts/check.sh` passes; `./jimos test`: every session; `scripts/check.sh --device`: every Blackfin
test. No audio golden hash changed. The two play-style pages, the twelve instruments, the tape and the mixer all load
isolated in the simulator sessions (the log's "loaded ... , isolated"). Goldens: stack-all.png (39 towers, the
play-style pages among the synths and the drums).

**On the unit** (one RAM run of `jimos-os-nostore`, gate record 54eceac4...; S5): the 39 modules load isolated from
the image's copy, the two play-style pages among them. Synth mode's T2 shows the voice page (blue turned: attack 12
ms), its shift layer the play mode (blue: mono), shift + T2 the list "play styles" with `voice` in use; drum mode's T2
the dynamic envelope; mixer mode's T2 the EQ under "master bus / eq", shift + T2 the list "master / master bus" with
`eq` in use. Screenshots read from the unit (`jimos screenshot --target device`), inputs sent with `jimos do`. The
log after it: late 0, no fault, no crash record, 42 frames a second, the stack's least free 1524 bytes; the load with
nothing playing 134 per mille (gears 13, the voice page 0, drumsynth 7, the envelope page 0, mic 13, tape 45, the
master's eq 16, mixer 20, recorder 11, tempo 9), against 106 read from the installed image just before, whose setup
had the library as the input and no line for the master's EQ: the two aren't the same setup, so this is a reading,
not a comparison. Not heard: no note was played, so the play style's effect on the sound is confirmed only in the
simulator and the Blackfin tests.

## E300: The master secondary; no master-bus effect; mixer mode's keys (2026-12-09, types lane)

**The owner (2026-12-09), replacing part of E280:** "on master, three should just be the effects rack. Four should
be modulators. Two should be a type of module called master secondary. And I think what I want to put in there is
nothing right now but is open for whatever module developers want to do. So get rid of this idea of the master bus
effect because we already have an effects list ... it was stupid in the first place."

**Removed.**
- The effect settings `"master-bus"` and `"effect-list"`: `tools/mkjmod.py`'s `TYPES` has no key for any type now,
  so `mkjmod`, `check_modules` and `jimos module check` refuse both as unknown fields (`check_modules --self-test`).
  The header's bits 2 and 3 are written 0 and not read (`JIM_MODFILE_MASTER_BUS`, `_NO_EFFECT_LIST`, `_SETTINGS`
  gone). `jim_os_module_settings` is gone, and with it the system service's `settings` word and
  `JIM_SYSTEM_MASTER_BUS`, `JIM_SYSTEM_NO_EFFECT_LIST` (nothing read them: the stack didn't).
- The master bus's place, its page and its list, `put`'s refusal by setting, and the rule that filled the place at
  start. `modules/eq/module.json` loses the key: the EQ is an effect as any other, offered in every effects list.
- **The EQ is put nowhere by default.** `apply_defaults` fills the fixed places (tape, mixer, the two instruments
  and their play-style pages, clock, recorder, input) and no chain: **a fresh unit's master rack is empty**, as the
  channels' racks are. The owner adds the EQ to the master's rack or a channel's from the effects list (shift + T3).

**Built.**
- **The type `master-secondary`** (kind 14). The master's place 0 takes one, and nothing else; nothing fills it.
  Its contract (docs/modules.md, "The master secondary"; ADR 0020, section 3, amended): a page in mixer mode as any
  module's (its `draw()` or the kit's blocks, parameters, taps, keys, `idle()`, `save`/`load` kept with the setup,
  any capability, isolated); it needs `init`, `handle_event`, and `draw` or a named first parameter. `process()` is
  optional: with one, the core gives it the master's stereo sound in place **after the master's effects rack and
  before the click, the recorder and the output's meter**; without one it is a page only and the audio path never
  calls it. The order in `jim_os_audio`: channels (source, inserts), summed; the multitrack and the mixer; the
  master's effects 1..n; the master secondary; + the click; the recorder; the output's peak.
- **Mixer mode's keys:**

  | Mode | T1 | shift + T1 | T2 | shift + T2 | T3 | shift + T3 | T4 | shift + T4 |
  |---|---|---|---|---|---|---|---|---|
  | synth, drum | the instrument | the sound browser | the play style | the play styles | the effect shown | the effects list | the modulator shown | the modulators list |
  | mixer | the mixer | the mixers | the master secondary | the master secondaries, "none" first | the master's effect shown (its rack) | its effects list | its modulator shown | its modulators list |

  T2 with none installed: the standard "no ... installed" page ("no secondary installed", how to add modules).
  With some installed and none chosen: "no secondary" and shift + 2 for the list, as an empty rack's page. The
  list's first row is "none" (in use while the place is empty): an orange click on it empties the place. The slot
  lists had no such row until now; this is the first place that is optional.
- **The guide (v2.2), chapter 9** (as E280 read it): T1 mixer, T2 EQ, T3 master effect, T4 master out. JimOS's T1
  and T3 follow it (T3 a rack, not one effect); T2 and T4 are the owner's choice above.
- `modules/trim`: the example and the test fixture, a level on the master (its page the kit's blocks from one
  parameter, bit-transparent at the top), not in the default set. `jimos module new NAME --kind master-secondary`
  writes a working one (the scaffold's effect code under the new kind; `jimos sdk check` builds it for the unit).
  The stack shows a master secondary with the mixer; `jimos module info` and `list` name the type.
- A setup saved while the master's place 0 held an effect (E280 to E291) names `org.jimos.eq` there: it is left
  out without the "not installed" notice (it is installed, only no longer of that place's type). Read, not
  tested: no session has such a file.

**Measured** (`bench_os_audio`; simulator cycles: compiled code in L1, an instruction-level estimate with no cache,
SDRAM or stall model; a 128-frame block, 1,161,000 cycles of audio time):

| Case | before (af1e159) | after |
|---|---|---|
| one channel heard | 4825 | 4817 |
| two channels heard | 6546 | 6538 |
| two, and the platform's input | 7919 | 7911 |
| the same, a near-free effect on the silent input channel | 10205 | 10197 |
| the same, a master secondary that is a page only (no `process()`) | | 10237 |
| the same, a master secondary whose `process()` copies its input | | 10957 |

- **The empty place costs nothing**: 8 cycles a block less than before (the same test of the place, after the rack
  instead of before it, marked unlikely; the difference is the compiler's layout). A page-only module costs 40
  cycles a block (one read of its descriptor a chunk); one whose `process()` copies its input 760 a block, the copy
  included.
- **The idle cost saved: the flat EQ**, 1193 cycles a 32-frame block (`bench_effect`, measured again here, the same
  figure as E282's: 0.41 % of the audio time), which every unit paid from E280 whether or not the EQ was ever
  opened; and its memory, 624 bytes of fast memory (status-system.png: 3.2 KB free of 6.1, 2.6 before) and 12 KB of
  big memory. On the unit E291 read the master's EQ at 16 per mille of the load with nothing playing (isolated, in
  SDRAM through the caches): that line should be gone (a unit check below).
- L1 and the stack are what they were: code 45,856 of 49,152 bytes, data A 15,612, B 15,908; the stack's worst case
  3676 of 4080, 404 free against the margin of 400.

**Tests.** `test_graph` (`test_master_secondary`: what the place refuses, after the rack, a page-only one, emptied);
`modules/trim/tests` (golden, block-size invariance, bit-transparent at the top; host and Blackfin simulator);
`tests/ui/master_secondary.jss` (none installed; one installed and not chosen; the list with "none"; its page; a
held note silenced by it and back; help; "none"; its file removed: the empty page again); `m5_pages.jss` and
`stack_runs.jss` follow. `check_modules --self-test`: the two keys are unknown fields for an effect and for a synth.

**Goldens.** New: `master-secondary-none`, `-keys` (mixer mode's help: 1 mixer, 2 secondary, 3 effects, 4 mods,
shift + each its list), `-empty`, `-list`, `-trim`, `-help`. Changed: `stack-all.png` (the EQ's tower moved: it is
listed with the effects in their order, no longer first as the module at the master's place) and
`status-system.png` (fast memory 3.2 KB free, 2.6 before: the EQ's state isn't taken at start). **No audio golden
hash changed**: the EQ was bit-transparent while flat, and no session or test turned the master-bus EQ's bands.

**Not done on the unit** (another lane holds it). To check there:
1. Mixer mode, T2: "no secondary installed" with the two lines on how to add modules; every key harmless.
2. Shift + T2: the same page under "master / secondary"; a blue click goes back.
3. T3: "master / no effects" on a fresh setup (no EQ anywhere); shift + T3: the effects list, the EQ among them;
   added, it shows and sounds as before.
4. T4: the master's modulators; shift + T4 their list. T1: the mixer; shift + T1: the mixers.
5. Help on an empty rack in mixer mode: the four keys' lines (the "2: secondary" label is the tightest: it ends
   one pixel before key 3's icon in the simulator).
6. The log's load with nothing playing: no line for the master's eq (16 per mille in E291), and the total lower by
   about that.
7. `jimos module install modules/trim --target device`: T2 says "no secondary" and points at the list; shift + T2
   lists "none" and "trim"; chosen, its level turned to 0 silences the output and the album's recording; "none"
   empties the place; removed (`jimos module remove`), T2 is the "no secondary installed" page again.
8. A unit whose setup was saved by an E280 to E291 image: it starts without a "not installed: eq" notice.

## E292: The envelope is a curve the play-style module supplies (2026-12-09, play-style lane)

**Question.** The core's play style held four ADSR stages (E283). The owner wants the general play style
(docs/plans/expression.md): the core holds a shape, the play-style module decides what an envelope is. Can the core
play a general curve at the ADSR tick's cost, bit for bit what it played before?

**The format** (`jim/dsp/curve.h`, 100 bytes). A `jim_curve` is up to eight segments: `held` of them played while
the key is down, then a wait at the last one's target (or, `loop` 1..held, back to that segment), then `released`
of them from wherever the level is when the key goes up. A segment is a target (0..Q31_MAX), a rate and a kind:
`LINE` (the rate added or taken a control tick until the target), `FALL` (the distance above the target times the
rate, a Q31 factor, a tick: the exponential decay and release were this), `EASE` (the same towards a target from
either side), `HOLD` (the rate in ticks, the level kept). Each ends exactly on its target (a fall within
`JIM_CURVE_FLOOR`, -80 dB), so there is no click at a join; a release starts from the level the voice has; a
retrigger starts the held part from the level the voice has. Unused segments and padding are zero, so two curves are
equal when their bytes are (`jim_curve_same`). `jim_curve_ok` is the core's check: counts, kinds, targets within
0..Q31_MAX, a line's step at least `JIM_CURVE_STEP_MIN` (60 s from nothing to full), a factor at most
`JIM_CURVE_FACTOR_MAX` (60 s to -60 dB), a hold at most 65535 ticks (47.5 s).

**What plays it.** The voices keep the curve decoded (`jim_curve_play`: a target, a rate, a kind and the next stage
for each of ten stages) and each voice eight bytes (`jim_curve_at`: level, stage, speed, a hold's count; a voice is
still 44 bytes). `jim_curve_tick` is one switch on the stage's kind. A curve changed under a sounding voice
(`jim_curve_play_moved`) keeps its level and its place: the same segment, or the last one if the part got shorter.

**Where it lives.** The classic curve is the play-style module's idea (`jim_curve_classic(rise, fall, level, end)`:
a line to full, a fall to the level, the wait, a fall to nothing): the core no longer has the words. The play
style's first four settings are the module's own values (`JIM_PLAY_STYLE_OWN`), which the core keeps and plays
nothing by. The curve travels beside the row: `jim_play_style_set_curve` (and `set_tuning`, used from E293) asks,
the service checks it (an isolated module's pointer must be in its own memory, `jim_isolate_owns`; asked from
`idle()` or `background()`), stages a copy (`shapes_staged`, as `style_staged`), and the reducer checks the staged
copy again and takes it (`JIM_ACTION_HOST_PLAY_CURVE`); the state gives `curve`, `tuning` and a serial `shapes`
that moves only when one of them did. The shapes are in SDRAM (`jim_service_play_shapes`): read when they change,
never a tick. A sound saves the curve (`CURV`, and `TUNE`) beside `VOIC`; a sound saved before has none and loads
as the classic curve of its four values (test_sound_format, test_state).

**modules/playstyle** makes the classic curve of its four knobs in `background()` whenever the play style changed and
asks for it if the core plays another. Found by a golden (m5-octave: the gears turned differently): with the curve
made only when a knob turned, a sound captured between the turn and the curve's arrival was saved with the old
curve. Now the page's four always rule, a pass after any change.

**Bit for bit.** `tests/test_curve.c`: the classic curve against `jim_adsr` tick for tick over random gates and
knob changes (equal); each kind against a 64-bit reference; the limits; a general shape's hash, the same on the
host and in the Blackfin simulator. No audio golden hash changed (every engine's, and the sessions').

**Cost** (Blackfin simulator, instruction-level estimates; before -> after):

| | before | after |
|---|---|---|
| `jim_voice_tick`, steady (a voice, a tick) | 82 | 80 |
| `jim_voice_tick`, gliding | 192 | 209 |
| `jim_voices_note_on`, poly, stealing | 1072 | 1298 |
| sine held8 / sustain8 / glide8 (a 256-frame block) | 9122 / 6124 / 10032 | 9188 / 6238 / 10249 |
| gears held8 / sustain8 / worst8 | 41190 / 40966 / 71725 | 41268 / 41092 / 71803 |
| sink held8 | 47648 | 47694 |
| hottub held8 | 52630 | 52701 |
| bricks stack 8 | 47004 | 47018 |
| sampler eight voices | 18726 | 18872 |
| drumsynth eight | 37719 | 37719 |
| core audio, one channel / two | 4825 / 6546 | 4825 / 6546 |

The tick alone is two cycles cheaper; a whole instrument's block is 14 to 146 cycles dearer (gears +0.2 %, sine's
sustain +1.9 %, sampler +0.8 %): the curve's clock a tick, the voices' larger state, and the note's new choices
(note-on +226 cycles: note priority, the voice count, glide's when, velocity's shape, all E293's settings, at their
defaults here).

**Memory and stack.** The synth role's fast share 1536 -> 1664 bytes (`jim_voices` grew by the decoded curve;
docs/memory.md). L1 code 2576 bytes free (712 fewer: the note's code; the paced tick, mono's `play` and the
constants went to SDRAM), L1 data A 764 free (8 fewer), B 392. The stack's worst case is unchanged (3676 of 4080,
404 free). `process()` follows the play style in calls no deeper than before (72 bytes: `jim_voices_follow` is one
frame with every setting's work inline; the shapes are two calls made one after the other from `process()`'s own
frame, `JIM_PLAY_STYLE_FOLLOW`): sink's `process()` is at the module limit, 400 of 400, as it was.

**Result.** `scripts/check.sh`, `scripts/check.sh --device` and `./jimos test` (79 sessions) pass. Screen goldens
changed on purpose: stack-synths.png (belt's memory reads 1.6 KB, was 1.5) and status-system.png (fast memory 2.4
of 6.0 KB free, was 2.6 of 6.1); both looked at.

## E293: The play style's settings since: priority, glide's options, velocity, key tracking, voices, tuning (2026-12-09, play-style lane)

**Question.** docs/plans/expression.md lists what a play style should be able to say beyond the envelope. Can the
shared voices (`jim/dsp/voice.h`) take them as settings of the service, each default leaving the sound exactly as it
is, and the default path's cost as E292 left it?

**The settings.** The synth channel's row is 16 long (`JIM_PLAY_STYLE_SYNTH_SETTINGS`; it was 8), set through
`jim_play_style_set` as the others, saved with the sound (`VOI2`, after `VOIC`, which is as it was: a sound from
before has eight and the rest start as a channel does):

| # | Setting | Default | What it does |
|---|---|---|---|
| 8 | note priority | last | mono, legato, unison: the held note that sounds is the last played, the lowest or the highest; another is held unheard and heard when that one goes |
| 9 | glide when | always | or only a note played while another is held |
| 10 | glide kind | fixed time | or a constant rate: an octave in glide's time (a table of the step a tick, `jim_voice_glide_rate_table`) |
| 11 | velocity | on (all) | how much of the level velocity shapes: `full - (full - own) x amount`; 0: every note at full level |
| 12 | velocity on times | none (centre) | the curve's speed by velocity: up to two octaves slower (or faster) for the softest note; 127 plays it as written |
| 13 | key tracking, level | none (centre) | 6 dB an octave from middle C at either end, never past full level |
| 14 | key tracking, times | none (centre) | an octave of speed an octave from middle C at either end |
| 15 | voices | 8 | 1..8: poly's voices (the oldest taken for one more) and unison's stack (two, three or four, spread evenly; one is a mono voice) |

**The tuning** is the second shape beside the curve (`jim_tuning`, 28 bytes: an offset for each of the twelve
notes and a reference, tenths of a cent, each within an octave either way; `jim_play_style_set_tuning`, saved as
`TUNE`). Chosen because a scale's twelve offsets and a concert pitch are what an owner sets (A = 432 Hz is a
reference of -318), it is small enough to stage and check as the curve is, and a note's class is one multiply
(`note * 43 >> 9` is `note / 12` for 0..127, tested for all 128). A table of 128 pitches (the MIDI tuning
standard's shape) would be 256 or 512 bytes a channel and nothing here asks for it yet. A note takes its tuning when
it starts, to the nearest 1/256 semitone; the voices read the table only when it isn't all zero (`tuned`), so the
default's pitch path is one byte's test at a note-on and nothing a tick.

**A curve at another speed** (settings 12 and 14): one of 49 steps an eighth of an octave apart, 1/16 to 4 times.
The voice's stage says it is paced (its kind sends the tick to `jim_curve_tick_paced`, cold), which takes the steps
owed on the curve's own clock: `floor(n * s / 256) - floor((n - 1) * s / 256)`, so the steps are the same ones as
the curve as written, taken more or less often, and no rate is recomputed. A paced voice that reaches the wait goes
back to the plain stage (nothing to pace there) and is paced again at its release.

**Tests** (`tests/test_voice.c`): the defaults change nothing (a follow of the initial row, each note's level,
pitch and speed); the priority's rules on note sequences; glide only when legato, and at a constant rate (the same
step every tick, an octave in the shown time, two in twice it); velocity's amount (0, half, all) and its pacing (four
times slower at the top, four times faster at the bottom, the same at 127); key tracking of level and times; the
count for poly and for unison; every note's tuning, the limits, a refused table. `tests/test_sound_format.c`:
`VOI2`, `CURV` and `TUNE` read back as written, the old file as before. Every engine's golden hash and every
session pass unchanged with the sixteen settings at their defaults.

**Cost** (Blackfin simulator, estimates). At the defaults, as E292: `jim_voice_tick` steady 80 cycles, gears held8
41268, sine held8 9188, sink held8 47694, hottub held8 52701; core audio one channel 4817, two 6538. Off the
defaults: a paced voice's tick in its attack 173 cycles at a quarter of the speed, 364 at four times (four steps);
held at the wait 80, as a plain voice; a note-on with velocity and key tracking on level and times 2178 cycles
(1298 at the defaults), a tuned note-on 1879.

**Result.** `scripts/check.sh`, `scripts/check.sh --device`, `./jimos test` (80 sessions) pass. No audio golden
changed. L1 code 2504 bytes free, the stack's worst case unchanged.

## E294: The unit's keys play at velocity 127 (2026-12-09, play-style lane)

**Question.** The unit's keys have no velocity; the core sent 100 for each (to the instrument and to USB MIDI). The
owner: "since we don't have a way to detect key velocity it should be full level". Do the levels rise with it, or
are they scaled to stay?

**How the instruments scale.** Every synth multiplies a voice's level by `velocity`, linear (`struck x 258`, Q15:
25800 at 100, 32766 at 127), so 127 is +2.08 dB; bricks also opens its index with velocity. The drums scale each
hit linearly too, before their own shaper.

**Measured** (the simulator's master output, `--wav`, `tools/audio_stats.py`; notes sent as MIDI at 100 and at 127,
an eight-note chord C3 E3 G3 B3 D4 F4 A4 C5 held 2 s, each instrument at its defaults; dBFS):

| instrument | peak at 100 | peak at 127 | RMS at 100 | RMS at 127 | clipped samples |
|---|---|---|---|---|---|
| gears | -9.4 | -7.3 | -21.1 | -19.0 | 0 |
| sine | -14.1 | -12.0 | -23.9 | -21.8 | 0 |
| sink | -12.9 | -10.8 | -24.9 | -22.8 | 0 |
| hottub | -11.7 | -9.7 | -22.2 | -20.2 | 0 |
| bricks | -8.8 | -7.3 | -20.1 | -18.3 | 0 |
| toad | -12.7 | -10.6 | -23.1 | -21.0 | 0 |
| fabric | -3.9 | -1.9 | -17.2 | -15.1 | 0 |
| collage | -11.3 | -9.2 | -22.3 | -20.2 | 0 |

Drumsynth, hits at once: kick alone peak -6.3 at both (its own shaper sets the peak), RMS -10.6 -> -10.0; snare
-6.3 at both, RMS -19.1 -> -17.9; kick + snare -1.4 at both; kick + snare + hat -0.1 -> 0.0, no clipped sample;
four at once 68 clipped samples at 100, 100 at 127; all 24 keys 244 -> 296. (belt and the samplers need a sample:
not measured; their level is linear in velocity by the same code.)

**Decision: the levels rise.** A key is a note at full level, which is what the owner asked; scaling the level back
would make 127 mean what 100 did and leave no way to play at full level from outside either. Every synth's full
chord keeps headroom (fabric the least, 1.9 dB) and none clips. The drum kit was already at the ceiling with three
hits at once at 100 and clips a little more with four (100 samples against 68): its headroom is its own question,
not this change's (for the owner).

**Changed.** `KEY_VELOCITY` 127 in the shell's `play()` (the note event and the USB MIDI note-on). The sequencers'
default for a note that comes with no velocity (arp, endless: `VELOCITY`) 100 -> 127, so a step entered from the
keys or without one plays as the keys do.

**Goldens**, each changed on purpose and looked at: no audio hash (the engines' tests send their own velocities).
Screens that draw the sound, all a little louder (a gear a few degrees on, a meter 2 dB up, a scope's line taller):
belt-playing, bricks-playing, chef-hot, chef-sizzle, collage-playing, collage-spread, fabric-playing,
filter-envelope, fwfft-chord, fwfft-frozen, fwfft-shift, fwfft-shifted, gears-playing, halo-frozen, halo-ringing,
halo-shift, halo-shimmer, hottub-bubbling, hottub-lofi, m5-octave, module-file, moon-echoes, moon-shift,
moon-singing, moon-three, opto-limit, opto-squeezed, sink-flowing, sink-turned, tape-count-in, tape-features,
tape-level, tape-level-turned, tape-recorded, toad-oo, toad-singing. tape_level.jss's meter readings 35 -> 38 and
29 -> 34 (of 48); midi.jss expects `90 3c 7f` from the keyboard.

**Result.** `scripts/check.sh --device` passes.

## E295: The play-style page's three pages: envelope, notes, tuning (2026-12-09, play-style lane)

**Question.** E293 gave the synth's play style seven more settings and a tuning. Where do they go on T2, keeping the
first page as it is?

**What the guide says.** The OP-1 guide v2.2 has no convention for a page with more than a shift layer: its synth
pages are one screen each, shift giving a second row. So the first page stays as it is and the rest follows the UI
kit's own rule for more values than eight (docs/plans/ui-kit.md): pages, turned by a click of an encoder, each with
a shift row.

**Layout** (`modules/playstyle`; blue, green, white, orange; the click of orange goes on a page, the click of blue
goes back; opening T2 always shows the first):

| page | row | blue | green | white | orange |
|---|---|---|---|---|---|
| 1 envelope | | attack | decay | sustain | release |
| | shift | play mode | glide | unison | bend range |
| 2 notes | | voices (1 to 8) | priority (last, lowest, highest) | glide on (always, legato) | glide by (time, rate) |
| | shift | velocity (0 to 100 %) | vel times (-100 to +100 %) | key level (-100 to +100 %) | key times (-100 to +100 %) |
| 3 tuning | | note (c to b) | cents (that note, 1 a detent, a semitone either way) | a (400.0 to 480.0 Hz, 1 Hz a detent) | scale (equal, just, pythagorean, meantone, werckmeister; "custom" once a note is moved) |
| | shift | - | fine cents (0.1 a detent) | fine a (0.1 Hz a detent) | root (c to b) |

Pictures, with the UI kit: the notes page draws the voices as eight squares (the count lit), the priority as three
keys with the one that wins lit, glide on and glide by as two small glides; its shift row draws each of the four as
a line whose slope is the amount (flat: none). The tuning page draws the twelve notes as bars about a zero line
(up: sharp), the current note lit and a mark under it. Three small squares at the top right of every page show
which page it is; they are the one thing added to the first page (so m5-voice, play-style-mode and sampler-voice
changed: looked at, the dots only).

The values are recorded for sessions as `voice.<name>` (spaces as `_`: `voice.play_mode`, `voice.bend_range`,
`voice.key_level`), `voice.page` and `voice.layer` (envelope, play mode, notes, touch, tuning, tuning fine).

**The tuning** is the core's (E293), kept per sound. The page holds a copy to change and asks for it whole from
`background()`; it takes the state's whenever the shapes changed there (a sound loaded). A scale is a table of
twelve distances from equal temperament written from the root; the scale's name is found again from the twelve
when a sound is loaded, so nothing but the tuning is stored. The four tables were checked against their ratios
(five-limit just; fifths of 3:2; quarter-comma meantone, fifth 696.58 cents; Werckmeister III), each to a tenth of
a cent. The page uses `jim_curve_exp2_q16` to show the reference in hertz: one export more (105).

**Drums** (`modules/drumstyle`): unchanged. Of the new settings none applies as built. Note priority, glide, key
tracking, the voice count and tuning are about notes on a pitch; a drum key is a sound, not a pitch. The envelope
curve does not apply either: the drum channel's play style is the dynamic envelope over each hit (its four
settings). Only the velocity amount would mean something for drums, and the drum instruments apply velocity
themselves, not through shared code: it would need a fifth drum setting and each drum instrument reading it. Not
built: for the owner, with the drum kit's headroom (E294).

**Numbers** (the module file's own, from mkjmod, Blackfin): org.jimos.playstyle 12262 bytes (code 6036, rodata
1688); stacks init 16, handle_event 152 (of 276), background 124 (of 128), draw 380 (of 1288). All of it is off the
audio path (`JIM_COLD`): L1 unchanged (code 2504 free, A 764, B 392), the stack's worst case unchanged (3676 of
4080, 404 free). No audio golden changed; no benchmark figure moved (the page is not in a `process`).

**Tests.** `modules/playstyle/tests/test_playstyle.c`: the pages and their controls, the tuning (a scale from a
root, a note moved makes it custom, the reference in hertz and back). `tests/ui/play_style_pages.jss`: the pages,
the voice count heard (one voice: the second key takes it; five: all sound), the touch row, a just scale, A 432,
a root, the help, the first page on reopening, and each sound keeping its own. New goldens play-style-notes,
play-style-touch, play-style-tuning, play-style-tuning-fine: looked at.

**Result.** `scripts/check.sh --device` and `./jimos test` (81 sessions) pass.

## E296: A second play style with its own curve, and the author's documentation (2026-12-09, play-style lane)

**Question.** Can someone outside the core give the synth channel an envelope that is not an ADSR, isolated, with
only what docs/modules.md says?

**Built.** `modules/swell` (169 lines; not in the default set): a synth play style whose curve is a delay (HOLD), a
soft rise (EASE to full), a pulse while the key is held (EASE to a quarter, EASE to full, `loop` 3) and a release
(FALL to nothing). Its four knobs are the play style's first four settings, read its own way. No `draw()`: the page
is the core's blocks from its four parameters, the values in words by `show()`. It makes the curve in
`background()` whenever the play style's serial moved and asks for it if the core plays another, as JimOS's page
does.

**Isolated.** It declares only `play-style` and loads isolated in the simulator (`module: loaded org.jimos.swell
(disk), isolated`). Its module file for the unit (mkjmod, Blackfin): 2232 bytes (code 908, rodata 376), 10 imports,
all in the export table as it was after E295 (no export added for it); stacks init 0, handle_event 120 (of 276),
background 88 (of 128), show 104.

**Tests.** `modules/swell/tests/test_swell.c`, on the host and in the Blackfin simulator: the curve is asked a pass
after the start and after each change, never when nothing changed; `jim_curve_ok` passes it; played with
`jim_curve_tick` the level is nothing for the delay's ticks, rises to full, goes to a quarter and back twice over
while held, and ends after the release; released during the delay it is silent at once. The two curves
docs/modules.md writes out are built there as written and pass `jim_curve_ok` (the ADSR's attack of 10 ms is full
on the 13th tick). `tests/ui/play_style_swell.jss`: installed as a file, chosen with shift + T2, its blocks; with
gears (which knows nothing of it) a key held is silent 600 ms into a 1 s delay and sounds at 1.3 s; back on JimOS's
page the same four settings are attack, decay, sustain and release again and a note sounds at once. Golden
play-style-swell: looked at.

**Seen on the way.** The four own settings are shared by whichever play style is chosen: swell's delay at its top
is JimOS's attack at 10 s when the owner goes back. That is the design as decided (the core keeps four values and
plays nothing by them); a play style that wanted its own would need settings kept by module, which the play style
doesn't have. For the owner.

`./jimos module build DIR` fails for every module since E300 (`mkjmod: refused: unknown field 'computed'`: the verb
hands mkjmod the manifest with its computed fields, which mkjmod's field check now refuses; `modules/trim` fails the
same way). Not this lane's: the module file above was made with `tools/mkjmod.py build` as the tree's own build
does. For the types lane.

**Docs.** docs/modules.md, "The envelope's curve" and "The tuning": the format, each kind with its range and the
function that makes its rate, what key down and key up do, a worked ADSR and the pulse above, how and where to ask,
the limits (8 segments, a step every 0.73 ms, never asked about a note, one curve a channel). The settings table
(E293) is above it. docs/plans/expression.md: built, and what MPE needs from the event and the voice code.

**Result.** `scripts/check.sh --device` and `./jimos test` (82 sessions) pass.

## E297: The play style on the unit: the load, and each setting heard (2026-12-09, play-style lane)

**Question.** Does the unit play the curve and the new settings as the simulator does, and what do the shared
voices cost there now?

**How.** RAM runs only (S5): `./jimos run build/bfin-sim/platform/op1/jimos-os-nostore.ldr` at 53621a8 (E296), the
gate passed (record a967622c...), nothing installed and no file written. Inputs with `jimos do`; the sound and the
screen with `jimos record --target device --frameless --for N --do ...` (the unit's USB audio, which is its output
in numbers); the load from `jimos log --target device --once` (the unit's own meter, per mille of the audio time,
a line every 10 s). Before it, the same readings from the image the unit was already running from RAM: 6d0a9fe
(E291, before E292). Every figure here is the unit's unless it says simulator.

**Load, eight notes held 24 s** (f3 a3 c4 e4 g4 b4 d5 e5, each instrument's first sound; two readings each, 10 s
apart):

| | before (6d0a9fe) | after (53621a8) | the simulator's estimate of the change |
|---|---|---|---|
| gears, its own line | 164, 165 | 163, 164 | +0.2 % (41190 -> 41268 cycles a block) |
| sink, its own line | 196, 196 | 199, 200 | +0.1 % (47648 -> 47694) |
| the audio path, mean / max, gears | 319 / 358 | 292 / 334 to 340 | |
| the audio path, mean / max, sink | 337 to 338 / 367 | 314 to 323 / 354 to 359 | |
| nothing playing, all | 136 | 112 to 114 | |
| audio late | 0 | 0 | |

- gears is what it was. **sink reads 3 to 4 per mille more** (2 % of its own figure), which the simulator's 0.1 %
  doesn't predict. Not explained here: the two images differ in more than this lane (E300 is between them), a
  module's code runs from SDRAM through the instruction cache, whose layout moved, and the keys now play at 127
  where they played at 100. It is a reading of two images, not a controlled comparison.
- The whole path is lower after because the master's EQ (16 to 18 per mille) is no longer in a place (E300), not
  because of this lane.
- The voice page costs 0 on its line, shown or not.
- Late 0 throughout, no fault, no crash record (`jimos crash`). The stack's least free: 1524 bytes at the start,
  1468 after the sequence below, 1360 after the lists and the blocks page.

**Each setting heard.** One sequence of 28 notes and groups of notes on sink's first sound, run in the simulator
(`jimos-sim --wav`) and on the unit, both analysed by the same script (the sound's segments, their lengths, the
level over each third, the pitch from zero crossings). The instrument was meant to be sine: the list opened on
its sounds, not its instruments, so the turn chose nothing and both runs played sink. The comparison holds; the
pitch readings at a note's first 100 ms are sink's own start, the same in both.

| What | Simulator | Unit |
|---|---|---|
| the default curve, a note held 1 s | 1010 ms; -31.4, -31.9, -32.5 dB | 1010 ms; -31.4, -31.9, -32.4 |
| sustain 0, decay 25 ms | 10 ms of sound | 10 ms |
| sustain 100 % | -30.3, -29.6, -29.8 | -30.4, -29.6, -29.8 |
| attack 1.2 s | -42.2, -36.0, -32.6 | -42.1, -36.0, -32.6 |
| voices 1: a second key takes the voice, released: silence | 810 ms, then nothing | 820 ms, then nothing |
| voices 8: the same keys | 1210 ms | 1220 ms |
| key level none: f3, e5 | -29.4, -30.1 | -29.4, -30.0 |
| key level +100 %: f3, e5 | -32.9 (3.5 dB down), -30.1 (at the ceiling) | -32.8, -30.1 |
| key level -100 %: f3, e5 | -29.4 (at the ceiling), -38.1 (8 dB down) | -29.4, -38.1 |
| key times none, decay 224 ms: f3, e5 above -50 dB | 80 ms, 80 ms | 80 ms, 80 ms |
| key times +100 %: f3, e5 | 120 ms, 30 ms | 130 ms, 30 ms |
| A at 432 Hz: the a key | 864.5 Hz | 864.5 Hz |
| just, from C: the e key | 654.1 Hz | 654.7 Hz (653.7 mid) |
| equal again: the e key | 659.2 Hz | 659.2 Hz |
| mono, priority last: a held, e pressed | ends on 1319 Hz | 1319 Hz |
| priority lowest: the same | stays 880 | stays 880 |
| priority highest: a held, f pressed | stays 880 | stays 880 |
| glide always, 100 ms: a3 then a4, apart | a4 starts at 929 Hz, ends 877.5 | 916, ends 876.2 |
| glide on legato: the same, apart | a4 starts as any note (no glide) | the same |
| glide on legato: a3 held, a4 pressed | glides (915 Hz at its middle) | glides (903) |
| glide by rate: the same | glides (1018 at its middle; ends 879.9) | (1014; ends 880.6) |

(The keys' a4 sounds at 880 Hz: the keyboard's octave on this sound. A length is to 10 ms, the analysis's window,
and a level's last digit depends on where a window falls: 28 segments in both, each within 10 ms and 0.3 dB of the
other.)

**Not heard: the velocity settings.** The unit's keys all play at 127 (E294), where the velocity amount and
velocity on times change nothing by design, and `jimos do` sends no velocity. They are confirmed in the Blackfin
tests (test_voice) and the simulator only; a MIDI keyboard on the unit is the check still to make.

**A second play style on the unit.** `./jimos module push modules/swell --target device` (into RAM; `loaded
org.jimos.swell (usb), isolated`), chosen with shift + T2. Delay 1 s, rise 5 ms, pulse 478 ms: a key held 2.5 s
sounds for 1510 ms (the first second silent); with the delay at nothing, 2510 ms. The level goes from -30 dB to -42
(a quarter is -12 dB) and back, each way about 625 ms (the curve's 478 ms to -60 dB is 618 ms to its end at -80).
Back on JimOS's page a note is steady at -34 dB: swell's pulse knob at 60 is that page's sustain at 60 %, the four
settings being the same four (E296).

**Result.** The unit plays the curve, the voice count, key tracking, the tuning, note priority and glide's options
as the simulator does, and a play style written outside the core changes the envelope of an instrument that knows
nothing of it. Audio late 0. Open: sink's 3 to 4 per mille, and velocity from a MIDI keyboard.

## E301: What the storage gives a six-minute tape, measured on the unit (2026-12-09, tape6 lane)

**Question.** The tape is to be six minutes of eight tracks kept on the storage (docs/plans/tape.md): 254 MB, with
the 24 MB the tape has as a window round the head. Before a design: how fast do files read and write through the
store's own calls while the audio and the screen run, how long does a call and a main-loop pass take at worst, what
does the store's housekeeping do, what room is there, and what does recording wear?

**The manual.** Micron MT29F4G08ABBDA: "Endurance: 100,000 PROGRAM/ERASE cycles", "Data retention: 10 years"
(Features, p. 1); Table 33, "Program/Erase Characteristics", p. 118: a page program 200 us typical, 600 us at most;
a block erase 0.7 ms typical, 3 ms at most; 4 partial programs a page. The store (ADR 0011) programs a page a
main-loop pass, so its write rate is the pass rate times 2 KB whatever the chip could do.

**How.** `jimos-os-tapetest` (`platform/op1/src/tapestore_test.c`, JIM_TEST_TAPESTORE): jimos-os that, from 45 s
after start, works through files in a folder of its own with `jim/hal.h`'s storage calls only (write, read, stream,
remove; nothing names the NAND: SAFETY.md S3 untouched), a step a pass, and removes them. Its buffers are the first
MB of the multitrack's share, kept from the core in this image (an isolated tape is lent from 0x00400000, E286).
Four RAM runs (gate passed). The last with the conditions that matter: the tape's page on screen and animating, the
tape rolling (97 per mille), a note held: the audio path at 16 to 17 % of a block, the screen at 42 frames a second
before the test. The earlier three ran with a still screen (my `jimos do` missed the tape key): the "still screen"
column.

**Results** (the unit; each line 1 to 12 MB of files):

| | still screen | the tape's page animating |
|---|---|---|
| main-loop passes a second while the store works | 330-370 | 128-216 |
| write, 64 KB files, the next when the queue is empty | 505-580 KB/s | 296 KB/s |
| write, 128 KB files | 590-658 KB/s | 282 KB/s |
| write, 256 KB files | 630-699 KB/s | 242 KB/s |
| stream (the album's way), 4 MB | 577-635 KB/s | 418 KB/s |
| the write call itself (the copy into the queue): 64 / 128 / 256 KB | 3.0 / 5.2 / 9.8 ms | 3.3 / 5.7 / 10.7 ms (longest 3.9 / 5.8 / 11.0) |
| read, 2 KB a pass | 1.05-1.16 MB/s | 0.76 MB/s |
| read, 4 KB a pass | 1.7-1.9 MB/s | 1.23 MB/s |
| read, 8 KB a pass | 2.2-2.4 MB/s | 1.68-1.80 MB/s |
| read, 16 KB a pass | 3.0-3.4 MB/s | 2.24 MB/s |
| read, 32 KB a pass | 3.9-4.3 MB/s | 2.98 MB/s |
| read, 64 KB a pass | 4.4-4.9 MB/s | 3.23 MB/s |
| the read call: 2 / 4 / 8 / 16 / 32 / 64 KB, mean (longest) | 0.38 / 0.71 / 1.2 / 2.4 / 4.8 / 8.5 ms | 0.42 (0.87) / 0.78 (1.18) / 1.40 (1.79) / 2.65 (3.40) / 5.2 (6.3) / 9.3 (12.2) ms |
| the tape's own pattern, 20 s: 8 KB read every pass and a 128 KB file written every 1.45 s (88 KB/s) | reads 2.2-2.4 MB/s, the writes kept up | reads 1.08 MB/s, the writes kept up (140 passes a second) |
| the longest main-loop pass while writing | 20-32 ms | 30-38 ms |
| the longest pass while only reading | 4-17 ms | 10-22 ms |
| frames a second | (still) | 37.8-42.3 (a frame's gap at most 61 ms: one refresh missed now and then while files are made) |
| audio blocks late | 0 | 0 |
| words read back wrong (one in 64 checked, 20 MB a run) | 0 | 0 |

- **The read call's own rate** is 6 to 7 MB/s (E136's page mode, as the manual predicted); the main loop's pass rate
  is what bounds a tape that reads a piece a pass.
- **The store's housekeeping never held the loop**: with 12 MB written over three times (6,388 programs, 148 erases,
  48 blocks collected) the longest pass was 32 ms, the same as writing fresh files. It is one NAND operation a pass
  by design (ADR 0011), and that is what was seen: no pause of its own.
- **Every new file costs one pass of 20 to 32 ms** (16 files, 16 such passes), though its copy is 3 to 11 ms. The
  rest is the storage's change count: each file made restarts the sample library's walk of the drive (`samples:
  library: ... steps 20` twice a second throughout) and the modules folder's scan. A tape writing a chunk every
  1.5 s must not set those off (the design: the core counts its own changes).
- **Room:** 461 MB in all (3,696 good blocks; 34 MB bad, 4 MB reserve), 445 MB free on this unit. A full tape
  (254 MB) leaves about 190 MB.
- **Mount:** 0.30 s with 132 blocks used (the page mode). A full tape adds about 2,000 blocks, each a 768-byte
  summary: by E134's count about 2 MB more to read, under a second at the page mode's rate; to measure in stage 3.
- **Wear.** Recording writes one track: 88.2 KB a second, 5.3 MB (41 blocks) a recorded minute at normal speed,
  whatever is overdubbed (an overdub writes the track's new audio, not the tape). The store spreads writes over its
  free blocks: with 190 MB free (1,500 blocks) a minute of recording is 0.027 of an erase cycle a block; the chip's
  100,000 cycles are 3.6 million recorded minutes, seven years of recording without pause. With the whole area free
  it is seventeen. Not a constraint.

**What it means for the design.**
- Reading: eight full tracks at normal speed need 705 KB/s, at +12 semitones 1.41 MB/s. 8 KB a pass gives 1.1 to
  1.8 MB/s with the screen running; 32 KB a pass 3 MB/s at 5 ms a call. So: 8 KB a pass, 32 KB when the head is
  near the window's edge. Fast wind (8 times, 5.6 MB/s) and a hard scrub (12 times) outrun any of it: beyond the
  window they are silent.
- Writing: one track at normal speed needs 88 KB/s, at +12 semitones 176 KB/s; the store gives 240 to 420 KB/s
  with the screen running. Enough, with a margin under two at the top speed, and not enough for the album
  recording (176 KB/s) at the same time as a tape recording at speed: the write-behind's room in RAM takes the
  difference for a while.
- A chunk of 128 KB (1.49 s of a track): its write call holds the loop 5.7 ms, a full tape is 1,938 files (the
  store's index holds 4,096 objects, 1,024 a folder), and a power cut loses at most the chunk being filled and the
  one being written: about two seconds.

Not measured here: the album recording while the tape records; a nearly full drive (the store collects before it
writes when free blocks are near the reserve); the mount with a full tape. Stage 3.

## E302: The song on the storage: the core's side, and the tracks service's requests (2026-12-09, tape6 lane)

**Question.** E301's design, the core's half: can the multitrack's chunks and table be kept on the storage through
the store's existing calls, a short step a main-loop pass, so that a power cut at any flash operation leaves a whole
song?

**What was built.** `core/os/src/song.c` (the main loop's; SDRAM on the unit): files `tape/NN/CCCC` (the chunk's
number in hex, 256 names a folder) and `tape/table`; a queue of sixteen requests, the head carried out a step a pass:
a read of 8 KB (32 KB urgent), or one write, or one removal. The tracks service (ADR 0020) gives them to the
multitrack alone, and only where there is storage: state `song` (ready, the table's size, room, `asked`, `done`,
eight results) and requests `fetch`, `keep`, `commit`, `table`, each naming a place by its offset in the
multitrack's own big memory, so nothing of an isolated module's is trusted as a pointer. An isolated multitrack's
go through its call's queue of asks. The chunks a table drops are removed after it (one a pass). A multitrack put
or taken away, or the files given to a computer (disk mode), answers what waits with -1; disk mode isn't entered
while the song is busy. The sample library and the modules scan no longer start again at each chunk (E301: a
20 to 32 ms pass a file): the song counts its own changes and they subtract them, and the library doesn't walk
`tape/`.

**Result (the host's tests; `tests/test_song.c` over the unit's own store, yaffs_fs.c, on a NAND in memory).**
- Kept and read back after a restart, chunk for chunk and the table; what the storage hasn't reads as zeros.
- A fetch of 131,328 bytes takes 17 steps (5 urgent): the loop is never held for a chunk.
- The power cut at each of the 78 flash operations of {a new chunk, a chunk kept again longer, a table naming them
  and dropping another, the removal}: after 49 the old table with all its chunks as they were, after 30 the new
  with all of its. Never a table naming a chunk that isn't there or holds other sound.
- A full storage: the chunk is answered -1 in the same pass, the song there stays whole. A slow one (the store's
  queue full): asked again each pass, kept when there is room. One that never drains: -1 after three seconds, and
  the request behind it is carried out. A chunk with two wrong bits in a page: -1 and silence, never wrong sound.
- `tests/test_services.c`: only a multitrack is given the song; another module's forged ask is carried nowhere.

No cycle figure yet: the steps' cost on the unit is E301's (an 8 KB read 1.4 ms, a 128 KB write call 5.7 ms).

## E303: The tape on the song: a window of chunks in the memory, the rest on the storage (2026-12-09, tape6 lane)

**Question.** E301's design, the module's half: can the tape play and record a pool longer than its memory, the
audio path never waiting, its cost unchanged?

**What was built (`modules/tape/tape.c`).** The pool is cut into chunks of 65,536 samples, each with its 256 peaks
(131,328 bytes: a slot in the big memory, a file on the storage). The big memory's start holds the window's
records, a map (chunk to slot) and, with a song, the table's buffer and the bitmap of chunks in use; the rest is
slots (the unit's 24 MB: 182, 4.5 minutes of one track or 34 s of eight).
- The audio path: a cursor is cut at a chunk's edge and points into its slot, so reading a sample is what it was
  (`pool[base + p]`); a chunk that isn't here is silence (`missing`). Recording writes through a slot found once
  a chunk; it ends with "storage slow" rather than write where it has no slot, and never records over sound that
  isn't here to be heard (the overdub's old sound). One load and compare a block tells it the window changed.
- The main loop (`background`, every pass; its stack limit raised from 128 to 256 bytes in
  `JIM_MODFILE_STACKS`: the image's worst case is unchanged, 3676 of 4080): one request a pass at most. The chunk
  the head is about to reach (nearer than 2.2 s: urgent); else a chunk recording filled (a whole one at once, the
  pool's last when the recording is closed); else the nearest chunk wanted (20 s ahead the way the tape runs,
  round the loop, 8 s behind, the selected track first); else the table, once every chunk it names is kept, with
  the bitmap of chunks in use. The three chunks ahead of a recording always have empty slots.
- The table: the tracks' segments, the clipboard, the pool's length, as one file of 5,208 bytes, copied by the
  main loop and checked against a count the audio path moves at each change. At start the tape says "loading"
  until the table is read (the simulator: 0.7 s after start; three sessions now wait a second first).
- Without a song (a platform without storage, the host's tests) every chunk has its slot: the tape is as long
  as its memory, as before.

**Result (the host's tests, `modules/tape/tests/test_tape.c`, a storage in memory behind the song's requests, a
memory of six chunks, 8.9 s).**
- 20 s recorded: 14 chunks kept as they filled, then the table; from the start 12 s play back sample for sample;
  after a fast forward, what plays is the take; after a restart on the same storage (the memory full of
  something else) the same, with nothing written.
- An overdub across chunks plays old + new exactly; the old take's chunks leave the storage after the table.
- A loop of 12 s (longer than the memory) round three times, and 13 s backwards: every sample the take's.
- Lift and drop further on: the same chunks play there; the clipboard is kept across a restart.
- A slow storage (0.9 s a chunk): silence until the chunk is here, then the take, never wrong sound; recording
  where the old sound isn't here waits ("storage slow") and the take is as it was.
- A storage that takes nothing: "storage full", recording goes on into the memory until no slot can be given
  up, then ends; no table is written naming chunks the storage hasn't; when it takes chunks again they are kept
  and the table follows.
- The tape's 29 earlier tests (the golden behaviours, two chunks of memory, no song) pass unchanged; the
  simulator's six tape sessions pass with their goldens unchanged, now on the song.

**The audio path's cost (bench_tape, Blackfin simulator cycles a frame: instruction counts, no cache or SDRAM
model), before and after:** stopped 94.5 and 94.8; playing eight tracks 976.1 and 976.3; its tracks lent 1081.6
and 1086.0; recording 1326.4 and 1366.6 (the slot's check, the old sound's, the pool's top: 40 cycles a frame,
0.4 % of a frame's time). Not measured on the unit yet (stage 3).

**Not built.** The peaks of chunks that aren't in the window (the lanes draw those takes as a thin band); the
pool's numbering beyond 2^31 samples (13.5 hours recorded in all: the tape then says "tape full"); reusing the
numbers of an emptied tape.

**In the simulator, the whole OS (the same day).** Two sessions, the module isolated as on the unit (its requests
carried from `background()`), the tape started again by replacing its module (`module load`: a new state and
memory, as after a power-off):
- `tests/ui/tape_song.jss`: three seconds recorded are `tape/00/0000` to `0002` and `tape/table` a second
  later; started again, the take is there and plays; wound to 5:31 (41 s of fast forward), a take on track 2 there
  (chunks 2 to 4: the pool goes on, wherever on the tape), wound away and back, it is there and plays; started
  again, it plays backwards from its end; the track erased, its chunks 3 and 4 leave the storage and chunk 2 (the
  first take's end) stays.
- `tests/ui/tape_song_trouble.jss`: the simulator's store refusing everything (`store fail`), 23 s recorded:
  the sound goes on, "storage full" shown, no table; well again (`store well`), all of it kept within 3 s. A
  write every 400 ms (`store slow 400`), 30 s recorded: nothing shown, kept. Started again: both tracks.

One fault found by the first session: the screen stopped at "loading". The tape says `animating` while it
loads, and the frame after the table was taken was never drawn. The audio path now keeps the screen drawing a
quarter of a second after the window changes (the bar mark's count, `snap_flash`, with a bar no tape has).

## E304: The six-minute tape on the unit (2026-12-09, tape6 lane)

**Question.** E301 to E303 on the unit: six minutes recorded, wound through, overdubbed and kept, the audio never
late? What does it cost beside main's tape?

**How.** RAM runs of `jimos-os.ldr` (the gate passed each time; the storage mounted; nothing installed), the
unit's own keys by `jimos do`, the numbers from its log (10 s lines). The image seeds its own modules; the mixer
file on the unit was built for another JimOS and is refused (by main's image too), so this tree's mixer and
metronome were pushed into RAM. Main's image (b3350fa) was run the same way for the comparison. The tape is
isolated; its requests go from `background()`.

**Result: it works.**
- 3 s recorded: `tape/00/0000` to `0002` (131,328 bytes each) and `tape/table` (5,208 bytes) on the storage.
- Six minutes recorded on track 1 (to the tape's end, 5:59.9), a note held: 243 chunks. Then six minutes on track 2
  while track 1 plays (reading ahead and writing behind at once): 485 chunks in `tape/00` and `tape/01`, 64 MB.
  **Audio late 0 in both, the screen at 42 frames a second** but for one second at 21 in the twelve minutes (one
  frame of 24 ms).
- Wound with fast forward to 5:46 and played forwards, backwards, wound back 20 s and played: sound each time
  (the log's peak), late 0.
- The image run again from RAM (its memory cleared at start, 21,760 KB): the tape is back, both tracks, and plays
  at 4:46. Main's image run in between (it knows nothing of `tape/`), then this one again: still back.
- Three tracks erased: all 485 chunks gone from the storage within 30 s (a removal a pass). `tape/table` and the
  two empty folders removed with `jimos rm`: the storage is as it was.

**The cost (the unit's `cpu: per mille` of a block, means over 10 s; measured on the unit, not the simulator):**

| | main (b3350fa) | this |
|---|---|---|
| tape, stopped, no mixer | 23 | 22-24 |
| tape, stopped, its tracks lent to the mixer | 46 | 65-66 |
| tape, recording track 1 (nothing else on it) | 162 | 177 |
| tape, two tracks playing | 160 | 140-146 |
| tape, recording a track over the others playing (one in main's run, one and two here) | 224 | 183-185 |
| the audio path, recording over the others, mean/worst | 320/348 | 283-285/328 |
| the main loop's longest pass, stopped | 3-8 ms | 3-7 ms |
| the main loop's longest pass, recording | 4-8 ms | 22-28 ms (29 once) |
| a frame's wall time, recording, mean/worst | 2.6/3.2 ms | 9.3-12.1/12.7 ms |
| data CPLB misses a block, stopped / playing | 0.7 / 0.7 | 1.1 / 2.6 |

**Corrected in E305.** Main's two rows "the main loop's longest pass, recording" and "a frame's wall time" were
taken with the tape's page not shown (a key press was lost), so they aren't a comparison: with the page shown main's
are 10.0-10.3 ms and 8.3 ms. And "stopped, its tracks lent" is 41-42 since E305.

- **Stopped beside a mixer costs 20 per mille more, and the cause isn't found.** The Blackfin simulator counts the
  same instructions for that case (bench_tape's new "stopped, its tracks lent": 172.0 cycles a frame main's, 172.1
  this), so it is the memory on the unit, not the code. Moving the window's change count out of the big memory
  into the state (so a stopped tape touches none) changed nothing (65 before and after; kept, it is simpler).
  Playing and overdubbing cost less than main's, recording alone 15 more. To do: find it (the state's place and
  size against the data cache and the two page windows of an isolated module, E290).
- **The main loop's longest pass while recording is 22 to 28 ms** (E301 predicted a 5.7 ms write call a chunk):
  a chunk's write call and a frame's drawing in one pass. Nothing is late for it and the screen stays at 42, but it
  is the figure to watch (E290's were 3 to 8 ms).
- E301's write rate held: every chunk of the twelve minutes was on the storage when listed a few seconds after the
  stop. Whether the reads kept up while winding at eight times the speed wasn't measured (a chunk not yet here is
  silence); playing after each wind gave sound within the 6 s before the log's next line.

**Seen once, not the tape's.** At the first start `tempo stopped: misaligned access (00049960) at 000DA514` (the
metronome, isolated, with no mixer installed); not at the three later starts, nor on main's image.

**Not done on the unit.** A real power-off (the installed firmware is an older JimOS: the owner's steps are in
the report); a loop set across a window's edge and lift and drop there (the host's tests and the simulator's
sessions cover them); the storage full.

## E305: The slow device suite was the machine asleep; the stopped tape's 20 per mille; the long pass (2026-12-10, tape6 lane)

**Questions.** (1) After E304 `scripts/check.sh --device` didn't finish in the main checkout: `test_modstore` and
`test_tape_s0` to `s2` each "Timeout 925.76 sec", `bench_tape` and `bench_os_frame` over 15 minutes. What changed?
(2) E304's two regressions: the stopped tape beside a mixer (+20 per mille) and the main loop's longest pass while
recording (22-28 ms). (3) Does `background()` need 256 bytes of stack?

**1. Nothing in the code: the machine was asleep.** `pmset -g log` shows the Mac in idle sleep from 23:42 with a
dark wake of about 45 s every 16 minutes; its Sleep entries last 914 to 1068 s, and the "timeouts" (925.41, 925.76,
1088 s) are those lengths: ctest's timer counts the wall clock, the test ran for seconds of it. The same tests,
from a clean build of the Blackfin tier (the worktree's own `build/bfin-sim` removed), the machine kept awake
(`caffeinate -i -s`), under `bfin-elf-run`:

| | wall |
|---|---|
| test_tape_s2 | 15.4 s |
| test_tape_s1 | 18.6 s |
| test_modstore | 20.7 s |
| test_tape_s0 | 23.5 s |
| bench_tape | 72 s |
| bench_os_frame | 87 s |

`scripts/check.sh --device --full` from the clean build: exit 0, **321 s**, 146 of 146 passed. Its five slowest
(run eight at a time, so each is slower than alone): test_engine_toad_s0 168.8 s, test_engine_collage_s0 159.8 s,
bench_os_frame 120.5 s, bench_tape 99.0 s, test_filter 98.0 s: none of them the tape's tests. `scripts/check.sh
--device` after this entry's changes (13 of 146 to run): exit 0, **101 s**; slowest bench_os_frame 87.2 s,
bench_tape 73.0 s, test_tape_s0 23.8 s, test_modstore 21.8 s, test_tape_s1 19.0 s. Nothing was moved or shrunk:
there was no slow case to move. To do (the owner's choice, not done here): run the tier under a wake assertion
(`caffeinate -i scripts/check.sh --device`), since an agent's run at night meets the idle sleep.

**2a. The stopped tape beside a mixer: found, 65-66 down to 41-42 per mille (main: 46-47).** The stopped loop read
`s->shown` and `s->bounce` for every frame: the stores to the lent tracks could alias the state, so the compiler
read them again each time, and on the unit the state is an isolated module's small page (a miss is about 180
cycles, E290) fought over with the tracks' pages. Now both are read once before the loop and the lent tracks are
cleared a track at a time. Blackfin simulator (instruction-level, bench_tape "stopped, its tracks lent"): 172.1
cycles a frame before, **119.3** after. The unit (measured, 10 s means, same state and code addresses):
`tape/tape` 65-66 before, **41-42** after. E304's reading "the same instructions, so the memory" was right as far
as it went; the instructions were the cause of the memory's traffic.

**2b. The longest pass while recording: the cause is known, not removed.** First the comparison put right (the
tape's page shown in both, no log follower on USB; per mille and ms, the unit):

| | main (b3350fa) | this |
|---|---|---|
| recording track 1: tape | 161 | 177 |
| recording track 1: audio path mean/worst | 258/295 | 276/308-313 |
| recording track 1: longest pass | 10.0-10.3 ms | 22.3 ms |
| recording track 1: a frame's wall time | 8.3 ms | 9.3 ms |
| recording track 2 over track 1: tape | 170 | 182 |
| recording track 2 over track 1: audio path mean/worst | 268/314 | 282-283/324-325 |
| recording track 2 over track 1: longest pass | 11.6-12.1 ms | 25.3-25.8 ms |
| recording track 2 over track 1: a frame's wall time | 10.7 ms | 12.0 ms |
| two tracks playing: tape | 127 | 138-145 |
| two tracks playing: longest pass | 10.3-10.7 ms | 12.5-15 ms |
| stopped, tracks lent: tape | 46-47 | 41-42 |

Late 0 and 42 frames a second throughout, both. So the pass is 12 to 14 ms longer than main's, not the 20 E304
said. The pass's stages (new marks "background", "album", "song" in the pass log) show what it is made of:
`song 8.9 ms` (one chunk's write call: 131,328 bytes copied a word at a time into the store's queue, about
14.7 MB/s) and `draw 8.1-8.5 ms`, with `background 2.6 ms` when the tape asks for a keep in the same pass. A frame
(9-12 ms), a write (9 ms) and the rest (4-6 ms) don't leave room in one 23.8 ms refresh for the write to go in a
pass of its own. Tried on the unit and taken out again:
- the write held back until a pass that didn't draw (with a limit of passes): the long pass no shorter, since
  nearly every pass draws at 42 a second;
- the frame put off for the pass that writes: frames dropped (gaps of 40-49 ms, one second at 21 frames);
- the write held to the pass after a frame: the same long pass, and in the simulator (one pass a frame) two
  sessions changed.
What would shorten it is the write call itself: the store copying with the memory DMA (114 MB/s, E152: about
1.2 ms a chunk) or taking the chunk without a copy. That is the store's code in `platform/op1` (the Platform
lane), not done here.

**3. `background()`'s stack.** The tape's needs 220 bytes: its own frame 88, the span it asks for 80, the rest the
call into the core. It can't be brought under 128 without moving the request's arguments into the state, so the
limit of 256 (set in 23ed77d with the tape's first use of it) is needed by this tape. It is not in a commit of its
own: it went in with the code that needs it, before this was asked, and that history is already on main's checkout.
To drop it, `JIM_MODFILE_STACKS`' background figure in `core/os/include/jim/modfile.h` goes back to 128 and the
tape no longer loads.

**A chunk left behind, once.** After every track was erased on a song that had never written its table, one file
(`tape/00/0000`) stayed on the unit's storage through several runs. Neither the simulator nor a new host test
(`test_dropped_while_busy`: chunks dropped while the queue is full, and one dropped before the store wrote it)
reproduces it. The sweep now tries a refused removal again on later passes (up to 512) before it forgets the
chunk, instead of forgetting it at the first refusal. On a fresh song after that: two 32 s takes (44 chunks),
both erased, `tape/00` empty within 10 s. Not proven to be the cause.

**Seen beside this.** The tape's page keeps animating when stopped: its meter never falls to 0 below 64 (main's
too), a list of 2.4-5.5 ms every frame. Not changed.

**The unit after.** `tape/` removed with `jimos rm`; the root lists as before. RAM runs only.
## E306: A chunk's write handed to the store a part a pass: the longest pass while recording 22-27 ms to 14-17 (2026-12-10, store lane)

**Question.** E305: the longest main-loop pass while the tape records is 22 to 26 ms, against 10 to 12 before the
six-minute tape, and its largest stage is the song's write call (8.9 ms: the 131,328 bytes of a chunk copied a word
at a time into the store's queue). Can the call be made short without changing what reaches the chip, or when?

**Chosen: the hand-over in parts.** Not the memory DMA: a copy SDRAM to SDRAM by DMA reads and writes the bus the
panel's video has priority on (E103), needs the slot flushed from the cache and its own experiment against the video
and the audio; and E152's 114 MB/s was a clear (writes only). Not "no copy": the slot is the tape's, and the store's
queue would then hold a pointer into a module's memory for as long as the chip takes (a second and more), with the
store's ring order to keep. The parts change neither the hardware's use nor the queue's memory.
- `jim/hal.h`: `jim_hal_store_write_begin(path, bytes)`, `jim_hal_store_write_part(data, bytes)` (returns what it
  took: the platform's own step) and `_abort`. The unit's store (`store_nand.c`) takes 8 KB a call; the simulator's
  takes everything at once (its copy costs nothing and its passes are 33 ms apart: 8 KB a pass would have made a
  slow storage's catching up in `tape_song_trouble.jss` take 9 s).
- The filesystem (`yaffs_fs.c`; not the NAND driver, SAFETY.md S3, which is untouched): `begin` queues the whole
  write op at once, in its place in the order, its directories made, marked FILLING; the queue writes nothing of
  it, nor of what was asked after it, until the last part closes it; then it is the file read and the old one is
  hidden, as `jim_fs_write` did in one call (which is now `begin` and one copy). A file of its name asked while its
  parts come is the newer and is kept; a folder it is to go in can't be removed meanwhile; `abort` (the files going
  to a computer, the multitrack taken away) cancels it, nothing of it written.
- `song.c`: a write is a part a pass, so a step is still one read of 8 KB (32 urgent), a part, or a removal. The
  slot may change meanwhile only where it could before (the copy was made whenever the request reached the head):
  the tape gives a keep's slot to no other chunk until it is answered, and sound a recording adds to a kept chunk's
  end is kept again before a table names it.

**What reaches the chip is the same.** `test_yaffs`'s `test_parts`: from the same NAND, a 131,328-byte file in 17
parts with a store tick after each and a write asked after the first part, against the 16 ticks then the same file
in one call and the same write: the NAND's hash and its program count equal (the background collecting runs during
the parts as it would on idle passes). `test_song`: the power cut at each of the 78 flash operations, the old song
after 49 and the new after 30, as before; a 131,328-byte keep is 17 passes, no page programmed and the old file read
until the last; a hand-over dropped half way leaves the old file and an idle store.

**On the unit** (RAM runs, the storage mounted and written; the tree's mixer pushed into RAM; the tape's page shown;
no log follower during the stretch, the log read once at its end; 10 s reports. "Before" is this tree with the
store's part unlimited, so the chunk goes in one call as before, and E307's meter change taken out):

| | before (one call) | parts | parts and E308 |
|---|---|---|---|
| recording track 1: longest pass | 22.2-25.4 ms | 14.9-16.7 ms | 13.9-14.3 ms |
| its stages | song 8.9, draw 7.3-8.6, background 2.6 | draw 8.4-8.5, store 1.7-3.8, song 1.4 | draw 7.3-8.6, store 3.8-4.5, live 1.5 |
| recording track 1: tape, audio path mean/worst (per mille) | 170-173, 272-273/306-309 | 171-173, 271/303-306 | 172-173, 270-271/307-315 |
| recording track 1: frames, longest gap | 42 a second, 35-37 ms | 42, 27-28 ms | 42, 26-28 ms |
| track 2 over track 1: longest pass | 26.8-27.5 ms | 17.9-19.3 ms | 16.9-17.1 ms |
| its stages | song 8.9, draw 10.9-11.5, background 2.7 | draw 9.7-11.4, song 2.8-3.4 (a fetch's read), store 1.7-4.5 | draw 10.4-11.3, store 3.8-4.6 |
| track 2 over track 1: tape, audio path mean/worst | 176-177, 279/318-321 | 176-177, 278/315-320 | 177, 277/320-321 |
| track 2 over track 1: frames, longest gap | 42, 29-33 ms | 42, 27-28 ms | 42, 26-28 ms |
| stopped, no take yet: longest pass | 4.7-6.1 ms | 4.6-5.7 ms | 2.6-3.3 ms |

Audio late 0 throughout. The write's part no longer shows in the long passes (stages under 1 ms aren't logged; 8 KB
at E305's 14.7 MB/s is 0.56 ms).

**Six minutes on track 1** (parts and E308; a note held, to the tape's end, 5:59.9): 243 chunks in `tape/00`; over
the 36 reports of the recording the longest pass 13.9 to 15.2 ms (median 14.1), late 0, 42 frames a second (422-423
in 10 s), the longest frame gap 25-29 ms, the tape 171-172 per mille, the audio path's worst 310-316. Run again from
RAM: the take is there and plays. Erased: the 243 chunks gone within 30 s.

**What is left: the aim of 12 ms isn't reached.** The long pass is now a frame's drawing (8.5 ms, 11.3 over two
tracks) and the store's step in the same pass, 3.8 to 4.6 ms: one page programmed, with the driver's own checks
(the page well formed, its ECC computed again; the page still erased) and its sending. That is the NAND driver
(S3), not changed here. Main before the six-minute tape: 10.0-10.3 and 11.6-12.1 ms (E305).

The pass's report (`loop: longest pass: us N, stage n, ...`, every 10 s with the loop's line; `jim_os_pass_report`)
is new here: the longest pass of the ten seconds, its stages of a millisecond or more.

## E307: A stopped tape's page settles (2026-12-10, store lane)

**Seen (E305):** the tape's page kept drawing when stopped: its meter falls a fraction of itself a block
(`meter * frames >> 12`), which is 0 once the meter is under 64, so it never reached 0, and `animating` says the
page moves while the meter isn't 0. **Changed:** under 128 the meter is 0; `jim_ui_meter_db` draws nothing below
-48 dB (128 and under), so nothing seen changes. `test_tape`'s `test_still` now checks that the page stops
animating after the meter falls (it fails without the change).

**On the unit** (the same runs as E306; stopped 30 s after two takes, the tape's page shown):

| | before | after |
|---|---|---|
| frames drawn in 10 s | 422-423, every one the same as the last | 0-1 |
| a frame's present (draw + copy) | 3.6 ms: about 150 ms of the main loop a second | none |
| the longest pass | 8.3-8.5 ms (draw 3.6) | 3.1-5.8 ms |
| tape | 41 per mille | 39 |

The core's idle (E203) can't be measured with a computer on USB: it doesn't idle while USB's start of frames come,
so the gain is shown as the drawing time no longer spent.

## E308: The storage's numbers kept between calls: 0.56 ms a call, several a pass (2026-12-10, store lane)

**Seen:** after E306 the song's stage was still 1.0-1.4 ms, also when stopped. `jim_hal_storage_info` on the unit
counts the dead pages by reading all 4,096 blocks' records: **224,300-224,500 cycles, 0.56 ms a call** (measured on
the unit, the cycle counter around one call). The modules' scan asks every pass, the song every pass and twice more
for each part, the library and the storage page now and then.

**Changed (`yaffs_fs.c`):** `jim_fs_space` keeps its count of dead pages until a block's state, written pages or
live pages change (each place that changes one clears `space_ok`: `set_state`, `live_add`, a page programmed, a block
begun, erased or collected, the mount). Nothing in what the filesystem writes changes. `test_yaffs` checks the kept
count against a full count after every tick of every test (over 10,000 checks, none wrong).

**On the unit:** the song's stage left the long passes (under 1 ms); the stopped tape's longest pass 4.6-5.7 to
2.6-3.3 ms; recording track 1 14.9-16.7 to 13.9-14.3 ms; over track 2 17.9-19.3 to 16.9-17.1 ms (E306's table).

## E309: The chunk left behind (E305): not seen again in seven tries (2026-12-10, store lane)

**Tried on the unit** (RAM runs of E306-E308's tree, `tape/` removed before each so that every song is new and never
wrote its table; listed 15 s after the erase): 3 s on track 1, erased 0.1 s after the stop, and again at once; 3 s on
tracks 1 and 2, both erased at once; 3 s on tracks 1, 2 and 3, erased 0.3 s after; 12 s on track 1 (8 chunks, the
last still being kept) erased at once; 3 s on track 1 erased 1.5 s after (the chunks listed there first); and the six
minutes of E306 (243 chunks) erased. Every time `tape/00` was empty and only `tape/table` was left. **Not
reproduced; nothing changed.** E305's retry of a refused removal is the likely fix and was in all of these runs. If
it comes back: a chunk written after the last table (no table names it, and none is written after) stays until the
tape writes its next table, since at a start the song removes nothing until a table says what is used.

**The unit after.** `tape/` removed with `jimos rm`; the root lists as before.

## E313: The midi service: what arrives over USB MIDI, and messages out (2026-12-09, midi lane)

**Question.** Can a module read what a MIDI keyboard sends besides notes (controllers, program changes, pressure,
the clock), watch the notes, and send MIDI out, through a service as every other thing it touches (ADR 0020), with
the owner's rule kept: a note inside JimOS stays JimOS's own event, with MIDI's numbers, translated once at the USB
edge with nothing lost?

**Built.** The capability `midi` (bit 0x2000000; declared is given) and `config->midi` (jim/module.h):

| Part | What |
|---|---|
| State | `received` (a count of every message taken) and `queue[64]`, a ring each module follows with its own `jim_midi_reader` (`jim_midi_open`, `jim_midi_read`; `lost` counts what a reader 64 or more behind missed); `now`, the core's count of audio frames, which every message's `frame` is stamped with; `sent`, `dropped`; `listen` (0xFFFF: every channel is taken) and `send_channel` (0: the keys send on channel 1) |
| Requests | one, `send(kind, channel, number, value)`, behind `jim_midi_note_on`, `_note_off`, `_control`, `_program`, `_bend`, `_pressure`, `_poly_pressure`, `_realtime` (the clock, start, continue, stop) |
| Change | none signalled: a page showing what arrives says `animating` |

**The mapping, as the service promises it** (jim/module.h's table; docs/modules.md). Wire to `jim_midi_message`
and back, the same fields each way:

| Wire | kind | channel | number | value | bend |
|---|---|---|---|---|---|
| `8n note vel` | NOTE_OFF | n | note | release velocity | |
| `9n note vel` (1-127) | NOTE_ON | n | note | velocity | |
| `9n note 00` | NOTE_OFF | n | note | 0 | |
| `An note p` | POLY_PRESSURE | n | note | pressure | |
| `Bn c v` | CONTROL | n | controller | value | |
| `Cn p` | PROGRAM | n | program | | |
| `Dn p` | PRESSURE | n | | pressure | |
| `En lsb msb` | BEND | n | | | the 14 bits less 8192 |
| `F2 lsb msb` | SONG_POSITION (in only) | | | | 0 to 16383 |
| `F8 FA FB FC` | CLOCK, START, CONTINUE, STOP | | | | |

One thing is folded (a note on with velocity 0 is the note off it means). Not carried: system exclusive, time
code, song select, tune request, active sensing, reset. The events the core plays from them carry the same numbers:
NOTE_ON `note`, `velocity`; NOTE_OFF `note` and now the release velocity in `velocity` (it was 0; no instrument or
note effect in the tree reads it); and, new, a pitch bend from outside as JIM_EVENT_BEND to the instrument the
keyboard plays, `value` the bend times 4 (Q15 of the play style's bend range, exactly). Before this a bend from
outside was dropped.

**How it runs.**
- In: the platform hands each message to `jim_os_midi` in the main loop; the core writes it into the ring
  (`jim_services_midi_in`), then plays it as before. The unit's USB code (platform/op1/src/usb.c) passed only the
  three-byte channel messages; it now passes program change and channel pressure (two bytes), song position, and
  the single real-time bytes, by the code index of USB MIDI 1.0's table 4-1. No register it didn't already use.
- The stamp is the block the core took the message in. USB delivers in the main loop, so the unit knows no
  better; it is not sample-exact, and the docs say so.
- Out: a request is an action (`JIM_ACTION_HOST_MIDI_SEND`, the wire's three bytes), so the reducer stays the one
  place that decides: it checks the bytes again and puts the message in a queue of 64 the main loop empties into
  `jim_os_midi_out`, after the keys' own notes. The platform's side is unchanged (it already pulled from there),
  so no HAL call was added, and the simulator's `expect midi out` sees module messages as it saw the keys'.
- Bounds: 8 requests a main-loop pass from all modules together (so a module can't fill the core's queue of 16
  actions), 16 a chunk from the audio path (that queue's own size), 64 waiting; over that dropped and counted.
- Isolated: the request goes into the call's queue and is checked after the call (the capability, the bytes, the
  pass's ration). The state is the core's memory, read as every service's.
- The clock is delivered and nothing more: the transport doesn't follow it.

**The example.** `modules/wheel` (119 lines; not in the default set): a master secondary with no `process()`. Its
one block shows controller 1 as it arrives; turned, it sends controller 1; clicked, it sends middle C and, a quarter
of a second of `state->now` later, its note off. Its module file for the unit: 1460 bytes (code 588, rodata 396),
3 imports, stacks handle_event 60, background 84, show 100. One thing in the core for it, general: a page of the
kit's blocks with `show` and `animating` is drawn again while it says so (before, only with `draw` or `visual`).

**Tests.**
- `tests/test_services.c`, seven new: no table without the capability; every kind of message (20 cases, both ends
  of each range) sent, through the real reducer, out as bytes, and the bytes back in: the same message, privileged
  and isolated; every bend (16384), every note and velocity (128 x 128) and every song position in: nothing lost,
  and ten kinds of byte that aren't carried left out; a burst of 1000 with a reader that kept up (0 lost) and one
  that didn't (the newest 63 in order, 937 counted), the edge exactly, and the count's wrap; sends refused (21
  bad ones), the ration a pass and a chunk, the queue of 64 with 5 over it dropped; a queue forged by hand (18 bad
  words refused by the service and by the reducer, the ration kept, the capability needed).
- `modules/wheel/tests/test_wheel.c` (host and Blackfin simulator): against a service made in the test.
- `tests/ui/midi_service.jss`: wheel as a file, isolated: controllers in on two channels shown, other messages
  not its; a turn and a click out as `b0 01 64`, `90 3c 64`, then `80 3c 00`; a note from outside still plays,
  bent and released with a velocity; the keys' notes still go out. Golden midi-service-wheel: looked at.
- `tests/ui/midi.jss` unchanged and passing.

**Cost** (simulator cycles: an instruction-level estimate). The audio path: +5 cycles a 128-frame block (one
channel heard 4817 -> 4822; every case of bench_os_audio the same 5): the count of frames. No instrument's figure
moved. L1: code 2504 -> 2472 free (the reducer's case; the send and its check are cold), A 764 -> 760, B 392 ->
388. The stack's worst case unchanged: 404 free. The ring and the queue out (1056 bytes) are in SDRAM.

**Not done.** Choosing the channels (they are state; no request). System exclusive. The transport following an
outside clock. A sample-exact stamp. On the unit: nothing was run (another lane holds it). To check there: a MIDI
keyboard into the unit, notes at their velocities (E297's open check) and a bend heard; wheel installed, the mod
wheel seen moving; a computer receiving wheel's controller and note; the clock from a computer counted.

**Result.** `scripts/check.sh --device` passes (160 host tests, 118 in the Blackfin simulator).

## E314: Per-note expression (MPE): a note's id, its own bend, pressure and timbre (2026-12-09, midi lane)

**The question.** docs/plans/expression.md, "What MPE needs": can a note have its own bend and pressure, the same
pitch sound twice, and an MPE controller over USB play that, with a plain stream and every instrument exactly as
they were and the audio path no dearer?

**Built.**
- **The event.** A note's id is its note event's `value` (`JIM_NOTE_ID`; 0: none). `JIM_EVENT_EXPRESSION` (12)
  carries one note's bend, pressure or timbre: the kind in `param` (`JIM_EXPRESS_BEND`, `_PRESSURE`, `_TIMBRE`;
  `JIM_EXPRESS_START` added when it came with the note's start), the id in `velocity` (0: `note` names it, or
  `JIM_NOTE_ALL`), the value in `value`. `jim_event` keeps its six fields.
  - First tried: two new fields at the end of `jim_event` (the padding has room). Every positional initialiser in
    the tree then fails `-Wmissing-field-initializers` under `-Werror`, and so would an author's module. The unused
    fields of each event type carry it instead.
- **The voices** (`jim/dsp/voice.h`): `jim_voices_note_on_id`, `jim_voices_note_off_id`, `jim_voices_express`,
  `jim_voices_expressive`. The expression is kept in a `jim_voices_expression` block (112 bytes) the engine has in
  its state and names once; the bank holds its offset, not a pointer, so the state can still move.
  - First tried: the fields in `jim_voice` (20 bytes a voice, then 8). sink and hottub went over the synth's fast
    share on the host's sizes, and Gears' state went to slow memory in the simulator (1652 of 1664 bytes before).
    Hence the block, which only an instrument that plays expression carries. The bank itself grew 12 bytes.
  - A note's bend: `value * range >> 7` in 1/256 semitone, added to the voice's `offset`, so `jim_voice_tick` and
    the increment code are untouched. Pressure: kept as 7 bits; `touch` = 8192 + pressure * 258 * 3 / 4 (a quarter
    of the level to all of it, 12 dB), multiplied into the voice's `velocity`, so an engine's `process()` is
    untouched too. Both go 1/16 of the distance a tick, or land at once with `JIM_EXPRESS_START`.
  - A voice taken for a new note drops the old note's expression lazily: the expression remembers the voice's `age`,
    and the next tick or expression event forgets what belongs to another note. The note on does nothing for it.
  - Found by the tests: a note that was bent but never pressed fell to a quarter of its level (touch read "pressure
    0"). A `pressed` mask now says which notes had a pressure.
- **The play style**: setting 16 (the notes' bend range, 0 to 96 semitones, default 48) and 17 (pressure: off,
  level; default level). `JIM_PLAY_STYLE_MAX` 16 -> 20. At 24 the isolation test image's L1 data A overflowed by 4
  bytes. A sound keeps the two in a new chunk, VOI3; VOI2 stays at eight, so an older JimOS reads a new sound (it
  skips VOI3) and a new JimOS gives an old sound the defaults.
- **The USB edge** (`core/os/src/mpe.c`, pure: status and data bytes in, up to four events out): the MPE
  configuration message (registered parameter 6 on channel 1) makes a lower zone of 1 to 15 member channels; a
  member channel's notes carry the channel as their id; its bend, channel pressure and controller 74 are its note's;
  a note on is followed by the channel's standing values; registered parameter 0 on a member channel sets the
  notes' bend range (the configuration message sets 48). The master channel's pressure and controller 74 are every
  note's. An upper zone only takes its channels from the lower one. `state->mpe` (the midi service) is the member
  count. os.c keeps up to 16 sounding notes with ids, for their note offs.
  - A plain stream is taken as before with one addition: poly pressure is that note's pressure.
- **sine** plays it: the block, ids on its note events, and the expression event handed to the voices. Nothing in
  its `process()`. The other eight shared-voice instruments are unchanged.
- **The simulator**: `expect audio pitch HZ` (upward zero crossings of left + right over the last 100 ms, within
  1.5 %) and `expect audio peak > N` / `< N`.

**Tests.**
- `tests/test_voice.c`, five more: ids (the same number three times: two ids and a plain one, each ended alone);
  the bend at eight ranges across the values against a 64-bit definition, and its approach (monotonic, no overshoot,
  20 to 200 ticks); pressure against the definition, the setting off, with velocity and key tracking on; mono,
  unison and a stolen voice; and 6000 random plain steps on a bank with the block and one without: every voice
  field equal throughout.
- `tests/test_mpe.c`: a plain stream on all 16 channels, a lower zone, zones of other sizes and an upper zone.
- `tests/ui/mpe.jss`: the stream into the simulator with sine. Measured: a plain note 261.6 Hz, the channel bend
  293.6; two notes of middle C on channels 2 and 3, channel 3's bent up an octave, channel 2's note off: 523.3 Hz
  alone, then 130.8 bent down; pressure 0 -> 127 -> 0 on one note: peak 228 -> 911 -> 228 of 32767 (asserted < 400,
  > 700); registered parameter 0 at 12 semitones: a full bend 523.2; the zone ended: a plain stream again.
- `tests/test_sound_format.c`: VOI3 written and read back, VOI2 unchanged.
- Audio goldens: none changed (160 host tests). One screen golden: `stack-all.png`, sine's tower one cube taller
  (its file grew, to 4096 bytes); looked at.

**Measured** (the Blackfin simulator's cycles: an instruction-level estimate, no cache or SDRAM model):

| | Before | After |
|---|---|---|
| `jim_voice_tick`, steady (a voice, a tick) | 80 | 81 |
| `jim_voice_tick`, gliding | 209 | 209 |
| `jim_voice_tick`, a paced curve at 1/4, at 4x, held | 173, 364, 80 | 174, 365, 81 |
| `jim_voices_note_on`, poly, stealing | 1298 | 1291 |
| `jim_voices_note_on`, velocity and key tracking | 2178 | 2170 |
| `jim_voices_note_on`, tuned | 1879 | 1872 |
| sine, 8 held, a sustained 128-frame block | 9188 | 9191 |
| sine, 8 held, worst block with the note ons | 20754 | 21267 |
| gears, 8 held (and worst8) | 41268 (71803) | 41271 (71806) |
| sink, 8 held | 47694 | 47697 |
| hottub, 8 held | 52701 | 52704 |
| bricks, a stack of 8 | 47018 | 47021 |
| the sampler, eight voices | 18872 | 18875 |
| drumsynth, eight | 37719 | 37719 |
| core audio, one channel heard | 4822 | 4822 |

- The tick's one cycle is the bank's test of one byte, shared by eight voices; a block's three are that, four
  ticks a block.
- New, for an instrument that plays expression: its note on (`jim_voices_note_on_id`) 1351, nothing expressed;
  an expression event 1006; a note on with its starting pressure, taking an expressed voice, 2421; a tick with
  all eight notes' bend and pressure on their way 449 a voice.
- On the way there: the id passed as a fourth argument through a wrapper cost a plain note on 21 to 90 cycles,
  depending on what the compiler then kept inline; the plain note on is now the whole function and one with an id
  leaves the id in the bank first.
- Memory: L1 code 3160 bytes free (2472 after E313: the mono stack's upkeep, which now also keeps ids, left L1
  for the cold section; `play()` was there already), data A 744 (760), B 372 (388). The stack's worst case is
  unchanged: 404 bytes free of a margin of 400. sine's handle_event needs 248 bytes of stack (276 allowed).
  - Moving all of mono's note on out of L1 was tried and refused: one more frame took four instruments'
    `handle_event` over a module's stack (284 to 296 of 276).

**Not done on the unit** (another lane holds it). To check there:
- A MIDI keyboard over USB: velocity heard (E297's open check), notes and bend as before.
- `modules/wheel` installed: a controller's mod wheel seen on its page, its controller and note arriving at a
  computer (E313).
- An MPE controller, if there is one, with sine: two fingers on one pitch bent apart, pressure swelling a note;
  the log and `state->mpe` after its configuration message; the load while eight notes move (the 449 cycles a
  voice a tick above is a simulator figure, in cold code: expect more through the cache).
- A keyboard with poly aftertouch with sine: pressure now changes a note's level.

**Left.** The play-style page doesn't show settings 16 and 17. The other instruments don't play expression (Gears
has no room in its fast share for the block). No instrument uses timbre. A range change and a note in the same
main-loop pass: the note is bent by the old range (the play style is published a block later).

## E321: A scaffold for every type an author writes (2026-12-09, author-experience lane)

**The question.** `jimos module new NAME --kind` wrote a synth, an effect or a master secondary. An author of a
note module, a modulator, a clock, a utility or a play style started from JimOS's own module and cut it down.

**Built** (`tools/jimos_module_sdk.py`, `SCAFFOLDS`: one table, the type's manifest words, its parameters and its
template). Eleven types from six templates:

| `--kind` | Template | What it does | Source, test (lines) |
|---|---|---|---|
| synth | synth | a saw through a low-pass with an envelope, four parameters (as before) | 176, 90 |
| drum | synth, the type changed | the same on the drum channel | 180, 90 |
| effect | effect | a tone control, a dry/wet mix and a level (as before) | 130, 89 |
| input | effect, the type changed | the same on the line input, asked for through the input service | 139, 89 |
| master-secondary | effect, the type changed | the same on the master's sound, after its effects | 133, 89 |
| note | note | every note played, and a second note above it | 112, 58 |
| modulator | modulator | a triangle wave that moves another module's parameter | 76, 65 |
| clock | clock | the tempo's page and a click on each beat (the transport service) | 101, 75 |
| utility | utility | a page in settings that counts an encoder's turns | 59, 29 |
| synth-play-style | play style | four of the channel's play-style settings, shown and changed (that service) | 68, 51 |
| drum-play-style | play style, the channel changed | the same for the drum's four | 66, 51 |

Each: declares `log` (and only what else its type needs), says one line at `init` through the log service, has a
test of its own (`tests/test_NAME.c`), and holds no capability it doesn't use. `jimos module new` for **tape, mixer
and recorder** says why not and where to start (`modules/tape`, `modules/mixer`, `modules/recorder`): each is a
whole part of the instrument written against the tracks and album services, a "minimal" one is several hundred
lines, and those services are changing this week (the tape lane).

**Checked.**
- `jimos sdk check` (scripts/check.sh's Blackfin part): exports the SDK into a temporary folder and, with only its
  `bin/jimos-module`, scaffolds all eleven, builds each for the unit (the code check included) and reads the file
  back: its type, its capabilities, isolated. 1.0 s for eleven, side by side (1.2 to 1.5 s for three before).
- `tests/test_module_scaffold.py` (ctest, one test a type, `test_module_scaffold_KIND`): scaffolds it, runs its own
  test, pushes it into a simulator's watched folder and plays it in a session: `loaded com.example.NAME (sim),
  isolated`, its log line, chosen from its type's list as an owner chooses it, its page's blocks, and where the
  type has something to hear or see, that: the synth and the drum sound and fall silent, the note module's notes
  end, the master secondary at its level's bottom silences the synth, the clock (the only one installed, so it has
  the tempo key) sets the tempo and clicks while the tape plays, a play style's turn changes the core's setting
  and the page shows it. The modulator's session stops at its page: that it moves a parameter is in its own test
  only. 2.1 to 3.5 s each, side by side; ctest's wall time is its longest test's, as before.

**Found on the way** (not changed here: `core/`, for the owner or the lane that holds it):
- **A note module, a modulator, a clock and an input need a `process()` that does nothing and four parameter
  names**, two or more of them "-": the core refuses a descriptor without (`audio.c`, `refusal()`). ADR 0020's
  "controls without placeholders" isn't built. The scaffolds carry the empty function and the names, each with a
  comment.
- **A utility's blocks drawn by the kit aren't recorded for `expect ui`** (the core draws them with recording
  off), so the utility's session compares two screenshots instead.
- **The catalogue holds 32 modules that aren't instruments**: with JimOS's default set installed, about five more
  from an author and the next is refused ("its list is full").
- The synth and the effect are 176 and 130 lines: more than a minute's reading. They are as they were; the new
  ones are 59 to 112.

## E322: The author's commands are run by a test, as typed (2026-12-09, author-experience lane)

**The question.** `jimos module build` failed for every module from E300 to 0cae356 (mkjmod refused the "computed"
field the build adds to the manifest it hands over) and no check noticed: each tool had its own test, none ran the
command. Which other author commands does nothing run?

**Read first.** At 0cae356 every command an author types was run by hand, in the tree and outside it: `module
list`, `info`, `test`, `check`, `build`, `new`, `push --target sim`, `install` and `remove --target sim`, `sdk
export`, then `bin/jimos-module` of the export alone.

**Found broken, and fixed.**
- **`jimos ui`, `screenshot` and `record` didn't see a pushed module**, though docs/modules.md says they do: only
  `jimos sim` watched `build/host/sim-modules`. They watch it now (`tools/jimos.py`); `jimos test` doesn't, on
  purpose (a session's result can't depend on what is lying in a folder: it loads with `module load`).
- **A pushed module wasn't there for the first command**: the simulator read the watched folder once a frame, so
  `jimos ui --do "instrument synth hum"` said "unknown instrument". It reads the folder once at start, before the
  first command (`platform/sim/main.c`). And `instrument`'s refusal says what is wrong: "no instrument named 'hum'
  is installed for that channel".
- **`jimos module install` and `remove` with `--target sim` printed the usage and exited 2.** Built: `install DIR
  --target sim --store DIR` puts the simulator's file into that store's `modules/` (a simulator started with
  `--store DIR` loads it as the unit loads its own: `loaded ... (disk)`), `remove ID --target sim` takes it from
  the store (`--store`) or from the watched folder (a pushed one). Neither writes to a mounted volume (refused
  before anything is made; a checkout that lives on one may write inside itself).

**Built: `tools/test_module_commands.py`.** Through `./jimos` as typed, 41 commands in three groups side by side:
a module of the tree (`modules/trim`: list, list --json, info by folder and id, test, check, build, the built file
read back, push, install into a store and a simulator session that finds it in mixer mode's T2 list, remove, the
volume refusal); a module scaffolded outside the tree (new and its refusals, check, build, info, test, push and a
session that plays it from its first command; a manifest key no module has and a capability that isn't one, each
refused by `build` with the reason); the SDK exported into a temporary folder and its `bin/jimos-module` alone
(new, test, build, info, push). And the tables: the scaffold's types, its test's, ctest's list and the usage
texts are mkjmod's `TYPES`.

**Where it runs, and why.** It needs the Blackfin toolchain (`build` makes the unit's file), so it is in
scripts/check.sh's Blackfin part. It takes 5.2 s, more than the default tier can give every time, so there it is
skipped when everything it reads is the bytes that last passed (the tools, modules/trim, the headers and test
support the SDK exports, the build files, the simulator, the Blackfin image; 0.1 s to find out), the way
tools/check_device.py skips a Blackfin test whose program didn't change. A change to a tool, to the SDK's headers
or to the core runs it. `scripts/check.sh --device` always runs it.

**Measured** (scripts/check.sh, warm, nothing to rebuild; a 14-core Mac, other lanes building beside it):

| | before | after |
|---|---|---|
| the default tier | 8 s | 8 s unchanged files; 13 s after a tool or the core changed |
| of that, ctest | 7.3 to 7.8 s (its longest test, test_halo) | the same (the eleven scaffold tests end inside it) |
| `jimos sdk check` | 1.2 to 1.5 s (three types) | 1.0 s (eleven) |

The header's "about 2 s" isn't what this machine measures before or after: test_halo alone is longer. Not changed
here.

**Not done on the unit** (no claim taken). The one check worth making there: `jimos sdk export DIR`, then in an
empty folder `DIR/bin/jimos-module new hum`, `build hum`, and from the tree `./jimos module push
hum/build/com.example.hum-0.1.0.jmod --target device`; `./jimos log --target device --once` should show `loaded
com.example.hum (usb), isolated` and `com.example.hum: hello from hum`.

## E323: The module guide as a new author meets it, and a check of its names (2026-12-09, author-experience lane)

**The question.** docs/modules.md read from its first line by someone who has never written a module: what is
stale, and how long until something of theirs plays?

**Method.** Every command of the first section typed as written, with `~` a temporary folder
(scaffold, test, push to the simulator, `ui`, `screenshot`, `record`, install into a store, build, info; in a
checkout and with an exported SDK); a scaffold moved into the tree's `modules/` and checked there. The unit's
commands were not run (no claim).

**Found broken by following it, and fixed.**
- **`jimos sdk export --help`**, which the guide gives for what the SDK holds, exported an SDK into a folder called
  `--help`. It prints the usage; an unknown option is refused.
- **`jimos module test DIR` and `check DIR` didn't build a test program that wasn't built yet** (a module just
  added to the tree; any module in a fresh build folder): ctest's listing gives no command for a test whose
  program is missing, the tool took the empty name as its target, and ctest said "Not Run". The test's name is
  its target then. `tools/test_module_commands.py` deletes trim's test program before it runs the command.

**The guide.**
- **"Your first module" is first**, six numbered steps: the SDK, scaffold (a table of the eleven types: what each
  scaffold is and where its owner finds it), test, the simulator (push, `ui`, `screenshot`, `record`, remove; how a
  type that isn't an instrument is chosen; why `jimos test` doesn't see a pushed module; `install --target sim`),
  the unit, make it yours.
- **"Privileged: what it means, and why you almost certainly don't want it"**: two paragraphs on the first page,
  the owner's comparison with a container's `--privileged`; the long section stays as the reference.
- **"What a descriptor must have"**, after the reference by type: what the core refuses, type by type (the empty
  `process()` of a note module and a modulator, the `"-"` name of an unused encoder), which no page said.
- Stale: the two lists of capabilities (neither had `tracks` or `album`, one lacked `play-style`), "(Open; ...)" on
  radio and power (a tier that no longer exists), a flag and two commands named only to say they are gone, "the
  three roles", trim's length, what `scripts/check.sh` builds, the claim that `jimos test` sees a pushed module.
- AGENTS.md: `module new --kind KIND`, `push --target sim`, and the scaffold as the quickest start in "Adding an
  engine".

**Built: `tools/check_module_docs.py`** (scripts/check.sh, 0.15 s). The guide's C examples are fragments, so they
can't be compiled alone; every name in them can be looked up. For docs/modules.md and AGENTS.md: each `jim_`/`JIM_`
identifier is in the tree's headers or sources, each `config->` field is one of `jim_module_config`, each
capability in a manifest example is one of mkjmod's, each `--kind` has a scaffold, each `jimos module`/
`jimos-module`/`jimos sdk` verb exists, each path of the tree exists; the first page's table is the scaffold's
types; every capability has its words under "The services"; no line of the guide over 120 characters outside a
table. On the guide as it was it found `JIM_FLAG_TRACKS`, `jimos module grant`, and eight long lines.

**Left** (the services section belongs to the lanes writing it): its table has no row for `tracks` or `album`,
though both have their paragraphs below it.

## E324: Controls without placeholders: what a type doesn't need may be absent (2026-12-10, author-experience lane)

**The question.** ADR 0020's section 4 (accepted, never built): an author had to write an empty `process()` for a
note module and a modulator, and name every unused encoder `"-"`, or the core refused the module. Can the rule be
one sentence, "what your type doesn't need, leave out", everywhere a descriptor is judged?

**Built.**
- **The core** (`core/os/src/audio.c`, `refusal()`): every type needs `init` and `handle_event`; a note module needs
  `notes` and a modulator `modulate`, and neither needs `process()` (the audio path calls it only for a channel's
  source, its effects, the mixer and the master secondary, which checks for null); every other type with audio
  needs `process()`; a page type keeps its rule (`draw` or a named first parameter). An encoder's parameter may be
  unnamed: unused, no block, no help line, no value sent (`test_graph.c`'s `test_absent` counts the parameter
  events). A name that is given is still 1 to 12 characters. The `"-"` convention is gone from `os.c` (the blocks,
  the help).
- **The isolated path**: `run()` in `isolate.c` already returns before calling a null function (a bypass), and
  `mine_fn` accepts a null field: nothing to change. A note module's or a modulator's `process` is never reached.
- **The tools**: `mkjmod.descriptor_problems` is the core's rule in Python. `jimos module build` applies it to the
  compiled descriptor (a pointer field is given iff it is relocated; the offsets are jim/module.h's on a 32-bit
  target) and refuses with the reason; `check_modules.py` applies it to every module in the tree from
  `jimos-module-info`, which now reports `init`, `handle_event`, `notes` and `modulate` too. Both refuse a
  parameter named `"-"` (the core would show it as a control called "-"). The self-test has fourteen cases.
- **The tree**: arp, endless and lfo lose their empty `process()`; the four inputs, keep and sine lose their `"-"`
  names; the note, modulator and clock scaffolds likewise. The simulator's `module unnamed` (a probe with an
  unnamed second encoder) was refused; it now plays with that encoder unused (`tests/ui/settings.jss`).

**Measured.** No screen golden changed (86 sessions): `"-"` was already drawn as nothing. The stack's worst case was
12 bytes deeper with `param_block` inlined into `draw_blocks`; it is out of line (`noinline`): 408 free of the
margin's 400 (404 before). L1 unchanged.

**Unit check worth doing** (none done, no claim): with the default set installed, the arpeggiator, the endless
sequencer and the LFO each placed and played (they have no `process` now); the mic page shows gain on white alone.

## E325: The play-style page shows a note's own bend range and its pressure (2026-12-10, author-experience lane)

**The question.** E314 added settings 16 (the notes' own bend range, 0 to 96 semitones) and 17 (what a note's
pressure does: off, level) and left them off the play-style page. Where do they go in E295's layout?

**Where.** E295's three pages have one free control between them (the tuning page's shift + blue), and the two
settings belong together: both are how a note from an expressive controller (MPE, or a keyboard with poly
aftertouch) plays, neither is an envelope, a note-allocation, a touch-on-the-key or a tuning matter. So a fourth
page, by E295's own rule for more values than a page holds (pages turned by a click of an encoder): **expression**,
an orange click on from the tuning page, a blue click back. Blue: note bend (a semitone a detent, "48 st"); green:
pressure ("off", "level"). White, orange and the shift row are unused: unnamed (E324), so no block, no help line,
and a turn there asks nothing.

**Picture** (docs/drawing.md's lines and colours): over blue, a held note (dim) with its pitch's reach up and down
in blue, the whole height being 96 semitones and the dim marks each octave; over green, the note's level against
its pressure, a line from a quarter (none) to all of it (full), or flat with pressure off.

**Goldens.** New: play-style-expression.png, looked at. Changed, the page dots only (four, at the top right, 18 to
27 pixels in x 285..308, y 2..4), looked at: m5-voice, play-style-mode, play-style-notes, play-style-touch,
play-style-tuning, play-style-tuning-fine, sampler-voice.

**Tests.** `modules/playstyle/tests/test_playstyle.c` (the page, its values, its turns asked of the service, the
unused controls asking nothing); `tests/ui/play_style_pages.jss` (the page, its help, its clicks);
`tests/ui/mpe.jss`, heard: the MPE configuration message shows 48 st on the page; set to 24 there, a member
channel's note bent all the way up sounds at 1046.5 Hz (two octaves); pressure off there, an unpressed note plays
at its whole level (peak > 700, where it was < 400).

**Numbers.** org.jimos.playstyle 13082 bytes (code 6404, rodata 1884); stacks draw 384 (of 1288), handle_event 152
(of 276). All `JIM_COLD`, off the audio path: L1 and the stack's worst case unchanged.

**Unit check worth doing** (none done): T2, three orange clicks: the expression page; with an MPE controller, the
range its configuration message sets shown there.

## E326: Per-note expression in every instrument on the shared voices (2026-12-10, author-experience lane)

**The question.** E314 built per-note expression and sine played it. Can the other nine instruments on the shared
voices (belt, bricks, collage, fabric, gears, hottub, the sampler, sink, toad) play it too, with no plain note
sounding or costing any different?

**Built.**
- docs/modules.md's recipe in each: the `jim_voices_expression` block at the end of the state, named at init, notes
  on and off with their id, `JIM_EVENT_EXPRESSION` handed to the voices. Each already multiplies its level by the
  voice's `velocity` every tick, so pressure is heard with nothing in `process()`.
- **Memory.** The block is 112 bytes. On the unit (the module files' own sizes) toad went from 1664 to 1776, belt
  1652 to 1764, gears 1648 to 1760, hottub 1628 to 1740: over the synth's fast share (1664), so the share is 1792
  (`core/os/src/memory.c`, rounded to the arena's 32). It is carved from L1 bank A's fast region, which was 1792
  bytes: that region is now 1920 (`os_main.c`), so bank A keeps 128 bytes shared as before. **Spent: 128 bytes of
  L1 data A** (744 free, now 616). The isolation test image (E220), 12 bytes from full in bank A, keeps 1792: the
  share fills it, no synth is measured there.
- **Timbre** (MPE's controller 74) in the two with an obvious brightness: gears' and hottub's filter cutoff, 24
  semitones either way of the knob (0.375 semitone a step). The test of whether any note is expressed is once a
  tick in `control_tick`, which then runs one of two copies of the voice's control: a test a voice in
  `voice_control` cost 6 cycles a voice a tick (48 a block of eight in gears, 32 in hottub) and was taken out.
  The others leave timbre unused (no single parameter of theirs is plainly "brightness" a note at a time, or their
  state has its filter shared by the voices).

**Measured** (the Blackfin simulator's cycles: an instruction-level estimate, no cache or SDRAM model). New:
`bench/bench_instruments.c`, every instrument the same way (a C major chord of eight notes over two octaves,
velocity 100, initial parameters; the block of the note ons, then 200 held blocks of 32 frames):

| eight held, block mean | before | after |
|---|---|---|
| sine | 9103 | 9103 |
| gears | 41314 | 41180 |
| sink | 48398 | 48398 |
| hottub | 53259 | 51538 |
| bricks | 46932 | 46932 |
| belt (nothing recorded) | 6859 | 6859 |
| toad | 119347 | 119347 |
| collage | 161518 | 161518 |
| fabric | 80190 | 80190 |
| sampler (nothing recorded) | 2110 | 2110 |
| the existing benches: gears held8, sink held8, hottub held8, bricks stack 8, the sampler's eight | 41271, 47697, 52704, 47021, 18875 | 41137, 47697, 51006, 47021, 18875 |

- Six of them to the cycle. gears and hottub moved because their control tick is laid out anew (the two copies):
  gears 134 fewer, hottub 1721 fewer (the compiler now inlines the plain copy into the tick). The note ons: 58
  cycles a note more in each (`jim_voices_note_on_id`, E314's 60), 464 in the note-on block of eight.
- Stacks (the module files' own, mkjmod): handle_event 248 to 264 of 276 (fabric 264, the sampler 256, bricks
  252); gears' process 372, hottub's 356. The core's worst case unchanged: 408 free of the margin's 400.
- No audio golden changed: every module's golden hash on the host and in the Blackfin simulator, and
  bench_device_mirror's gears hash (0x96a5c325).

**Tests.** `tests/support/expression.h` (in the SDK too): `jim_test_pressure_swells`, a note with an id held,
pressure none, full, none (each 218 ms, the last 50 ms's peak; first 435 and 100, shortened by E328), the full more
than half again the louder of the others; and `jim_test_timbre_brightens`, the sum of |x[n] - x[n-1]| at timbre
none and full. Each instrument's test calls the first (belt with its test sample loaded, the sampler with a looped
recording); gears' and hottub's the second. Peaks unpressed, pressed, unpressed (of 2^31): belt 33.2M, 125M, 30.3M;
bricks 23.6M, 92.2M, 22.4M; collage 30.7M, 215M, 34.0M; fabric 50.6M, 185M, 45.7M; gears 17.2M, 104M, 31.2M (its
own filter envelope still moving); hottub 22.9M, 81.7M, 24.3M; the sampler 211M, 826M, 211M; sink 19.6M, 72.6M,
17.5M; toad 19.0M, 71.3M, 17.3M. Timbre's motion, none and full: gears 23526, 61630; hottub 9734, 56871. Screen goldens: stack-synths (belt's memory
"1.6 KB" now "1.7 KB") and status-system (the simulator's shared fast memory 2.9 KB of 5.8 KB, was 3.0 of 6.0:
its synth share is 128 bytes bigger), looked at.

**Unit checks worth doing** (none done): with an MPE controller (or a keyboard with poly aftertouch), each
instrument: a note pressed swells, two fingers on one pitch bend apart; on gears and hottub, sliding up a key
(controller 74) opens the filter. The log at boot: no synth's state "in SDRAM" (each fits the 1792 share). The
load of gears with eight notes held, against E297's figure.

## E327: Note effects keep a passed-through note's id (2026-12-10, author-experience lane)

**The question.** E314: a note with an id (an MPE controller's member channel) has its own expression, which the
core sends to the instrument directly, naming the note by its id. Between the keys and the instrument a note effect
gives the notes: does a key it passes on keep its id, and does a note it makes have none (two notes with one id
would take each other's bends)?

**Found.** Both note effects set `value` to 0 on everything they gave. The arpeggiator passes no key through (every
note is a step it makes): right as it was. Endless passes the keys through while recording (shift held: each key
is heard as played): those lost their id, so an MPE controller's note played into a recording had no expression.
The note scaffold (`jimos module new --kind note`) did the opposite: its second note, a copy of the played one, kept
the played note's id.

**Built.** Endless keeps each recorded key's id (`rec_ids`, 4 bytes of state) and gives it on the key's note on, its
note off and the note off a stop sends; the sequence's notes keep none. The scaffold's second note has none.

**Tests.** `modules/endless/tests/test_endless.c` (`test_ids`: two recorded keys with ids 9 and 10 heard with them,
the sequence a key with id 11 starts played with none, a key held at a stop ended with its id);
`modules/arp/tests/test_arp.c` (`test_ids`: a chord with ids 20 to 22, every note played without one); the note
scaffold's test (`a_note_keeps_its_id`). Golden hashes unchanged (the plain notes' `value` is 0 as before).

**Unit check worth doing** (none done): with an MPE controller, endless recording (shift held): each finger's
bend heard on its own note while recording.

## E328: The checks' times, measured; a Mac kept awake; the SDK's "next"; the synth scaffold and the play style (2026-12-10, author-experience lane)

**The checks kept awake.** E305 found the slow device suite was the Mac asleep: the simulators' clocks stop and
ctest's timeouts fire. `scripts/check.sh --device` (and `--full`) now runs the Blackfin tests under `caffeinate -i`
when on macOS with it there (`uname` Darwin, `command -v caffeinate`); elsewhere as before. An empty array under
`set -u` in macOS's bash 3.2 is an error, hence `${awake[@]+"${awake[@]}"}`.

**The times, measured** (2026-12-10, this 14-core Mac awake, other lanes' agents running beside it: load average
5.9 before; each run alone, nothing of this worktree to rebuild):

| | stated before | measured |
|---|---|---|
| `scripts/check.sh` | about 2 s | 10.8 s, twice (of it ctest 6.6 s; the module commands' test skipped, nothing it reads changed) |
| `--device`, nothing changed | "seconds" | 14.6 s (0 of 149 to run) |
| `--device` after a change to `core/` | (about 100 s) | 4.5 to 5.7 minutes (E324's and E326's runs: every program links the core) |
| `--device` after one module changed | "seconds" | the 15 s above and that module's tests (E325: test_playstyle, 0.9 s) |
| `--device --full` | about 130 s | 333 s (149 tests; the longest test_engine_toad_s0 197 s, test_engine_collage_s0 182 s, bench_os_frame 137 s) |

AGENTS.md and `scripts/check.sh`'s header say so. The `--full` figure is set by its longest shards, not by the
count: toad's and collage's first shards are each over 3 minutes of the simulator alone. E326's pressure tests made
them longer (toad_s0 184 s before, 197 to 208 after): `tests/support/expression.h`'s stages are now 218 ms (from
435), every instrument's test still passing with the same margin (E326's figures updated).

**The SDK's next step.** `jimos-module new` (the SDK's `bin/jimos-module`) printed "next: jimos module build DIR", the
checkout's command, which an author with the SDK alone doesn't have. It says "next: jimos-module build DIR (then:
jimos-module test DIR, jimos-module push DIR; the unit's file is in its build/)"; `jimos module new` in a checkout
(which runs the same script, `JIMOS_MODULE_FROM=tree`) says what it said.

**The synth scaffold and the play style.** Following the channel's play style means playing the shared voices: up to
eight voices (poly is the play style's own setting, so one voice can't be kept), each with its oscillator and level,
the envelope no longer the scaffold's own (its release knob goes), its test rewritten, and the drum scaffold (built
from the same template) needing the drum envelope instead. Not short: the scaffold keeps its own envelope and does
not declare `play-style`; its first comment gives the recipe, step by step (module.json, the state, init,
handle_event, process, the drum's alternative), pointing at modules/sine as the shortest instrument that does it.

## E331: An isolated module's stack is its own, as large as the pages allow, with a guard below (2026-12-10, decide lane)

**The decision** (docs/plans/owner-decisions-2026-12-10.md, 1): "are there strict limits in place for what modules
can use? I think just allow anything ... limiting right now feels premature." No per-callback stack budget for an
isolated module: its only limit is its own stack, a fault past it. A privileged module runs on the core's stack and
keeps `JIM_MODFILE_STACKS`.

**What was there.** An isolated call's user stack was at the top of its 4 KB context page with the core's exchange
below it (ADR 0019): the audio path's 1024 bytes, the main loop's 1536. A stack run past its end wrote into the
exchange, silently (the call's own queue and buffers). And mkjmod and the loader held every module, isolated or not,
to `JIM_MODFILE_STACKS` (`draw` 1288 bytes, `process` 400).

**The layout now** (platform/op1/src/isolate.c, op1_isolate.h; the CPLB facts as ADR 0019 cites them: PRM rev 2.2
p6-54 page sizes 1 KB, 4 KB, 1 MB, 4 MB, aligned; p6-63 the user bits; a user write to a page without CPLB_USER_WR
is EXCAUSE 0x23, an access no entry covers 0x26, Table 4-13 p4-43):
- **The audio path's** context is small page 1 (was 0): its user stack at the bottom, **1248 bytes**, the exchange
  above it (2848 bytes). Entry 13 can only be 4 KB or 1 MB here, and a 1 MB context would cost one of the six 1 MB
  pages modules' bulks use, so the stack is what the 4 KB page holds beyond the exchange the multitrack needs: its
  eight tracks and the sound, 40 bytes a frame plus the queue's 288, at 64 frames a call is two calls a 128-frame
  block, as before (69 frames then). The process exchange holds 320 frames (was 348): still one call a block.
- **The main loop's** context is the first arena page's MB 1, entry 13 as one 1 MB page in every main-loop call (it
  was 4 KB, and the whole MB in a drawing call only): its user stack at the bottom, **256 KB**, then its exchange,
  **4 KB** (was 2560 bytes: a `save()` may hand back 3.8 KB), then the draw window, 764 KB (was 1020; it needs
  about 100: the list's 64 KB, the path's working state and cells, the kit's record).
- **The guards:** small pages 0 and 255, below the two stacks, are never given to a module and never in a window. A
  user access there misses (or meets entry 12's core view, no user writes): crash_entry.S's `.Lmiss_page` finds it
  in none of the module's pages, a fault (0x26), which ends the call and stops the module as any fault does. 253
  small pages are left for modules (was 255).
- The draw window is now writable in any main-loop call, not only a drawing one: it holds nothing between calls (each
  drawing call sets up its canvas, its list and the kit's and the path's working state anew: `jim_ui_work_use`,
  `jim_path_work_use`), and the core checks what a drawing call leaves there after it, as before. SAFETY.md S10's
  list of what an isolated module may write says this in a commit of its own, for the owner.

**The tools** (`jim/modfile.h`: `JIM_MODFILE_STACK_ISOLATED_AUDIO`, `_MAIN`, `JIM_MODFILE_CALL_FRAME` 24 bytes at a
stack's top, `JIM_MODFILE_AUDIO_FIELDS`). A callback the audio path may make (init, handle_event, process, save,
load, bulk_used, notes, modulate, bulk_recording, bulk_wanted: audio.c calls each from the block somewhere, so the
conservative set) is measured against 1224 bytes, any other against 262 120. mkjmod refuses over them and warns
within an eighth; a privileged module against `JIM_MODFILE_STACKS` as before. The loader (`jim_modfile_stack_fits`)
the same, and an isolated module loaded where isolation isn't on (none of the jimos-os images: isolation starts at
boot) is held to `JIM_MODFILE_STACKS`, as it would run on the core's stack. A count over 65 535 (a main-loop callback
may need that now) is written as 65 535. The SDK's `lib/stacks.json` carries `isolated` beside `limits`.
`check_stack.py` still counts a module file at `JIM_MODFILE_STACKS` in the image's worst case: a privileged one
runs there, and an isolated call's core side is the core's own frames. The tape's `background()` (256) is within
both.

**Tests.** tests/test_modfile.c: an isolated file whose `process` takes its whole audio stack (1224) and whose `draw`
takes 65 535 loads; the same privileged is refused; one byte over the audio stack is refused;
`jim_modfile_stack_fits(.., 1)` refuses it on the core's stack. The isolation test image
(platform/op1/src/isolate_test.c, `jimos-os-isolatetest`, RAM only) gains four after its bus errors, from t = 21 s:
`deep_audio` recursing four levels of 272 bytes (1088 of its 1248) and `deep_main` 901 levels (245 KB of 256),
both returning the right sum; `bad_deep_audio` and `bad_deep_main` recursing without end, each to be stopped with a
fault whose address is in its guard page, the guards' words (written by the core at start) unchanged after, and an
empty call going on after them.

**Costs.** No instruction changed on a call's path (the windows' install has one compare less); L1: code and data
unchanged (3328 and 616 bytes free).

## E332: The master place, before the master's effects (2026-12-10, decide lane)

**The decision** (docs/plans/owner-decisions-2026-12-10.md, 4 and 5): the type `master-secondary` is `master` everywhere
(the type, `JIM_MODULE_MASTER`, `--kind master`, the docs, the word on screen: "master", its list "masters"), and
its place moves before the master's effects: the mixer, then the master (T2), then the effects (T3), then out. An
empty place costs nothing; a master module meets the same overload bypass as an effect.

**What was there** (E300): the master secondary ran after the master's effects, just before the output, and was
never bypassed by the guard.

**Built** (core/os/src/audio.c): the master unit's place 0 runs on the mixed bus, in place, before the effects
loop (`graph[JIM_UNIT_MASTER][0]`: a module with a `process()`, not bypassed; a page-only module is never run). The
guard (`jim_audio_guard`) now looks at place 0 of the master unit too, when its module has a `process()`; as
before it bypasses the place added last (a counter stamps each place as it is filled), so a master
module added after an effect goes first, and a removal gives the bypassed places another go. `CMD_BYPASS` accepts
the master place. trim ("the master's level, before its effects") and wheel follow; the scaffold's master is the
same with the new words.

**Tests.** tests/test_graph.c `test_master_place`: a master adding P and an effect doubling give 2P (the order),
with a second effect 4P; under the guard the master place (the newest) is bypassed first, reported by
`jim_os_bypassed`, back after a removal; a page-only master is never bypassed. tests/ui/master_place.jss (was
master_secondary.jss): the same screens, the new words (goldens master-*.png, were master-secondary-*.png: the
crumb "master", "no masters installed", "no master", "shift+2: master list", trim's help); midi-service-wheel.png's
crumb reads "master / wheel".

**Measured** (bench_os_audio, bfin-sim, an instruction estimate; cycles a 128-frame block, before → after): an
empty master place (the input-channel effect case) 10202 → 10212; a page-only master 10242 → 10232; one with a
`process()` 10962 → 10976. The empty place costs a load and an untaken branch, 10 cycles a block (0.08 a frame).

## E333: The click never reaches the recorder (2026-12-10, decide lane)

**The decision** (docs/plans/owner-decisions-2026-12-10.md, 4): "The click never reaches the recorder: it joins after
the recorder (or goes to headphones only, per the clock's setting), never on a path the album records."

**What was there.** jim_os_audio added the clock module's sound (the click) to the master after its effects and
before the recorder, so the album recorded it. The destination setting signal-flow.md planned (headphones only, or
into the master) was never built: no clock has it, the click went to every output.

**Built** (core/os/src/audio.c): the click is added after the recorder, before the output's meter: still every
output (the speaker, the jacks, USB), never a recording. The tape never had it (it records the channels). A
headphones-only destination stays the clock's setting to build; either way the album can't hear it now.
signal-flow.md, docs/modules.md, ADR 0020's amendment, m5-mix.md, core-state.md and the headers say the new order.

**Tests.** tests/test_graph.c `test_mixer_recorder_clock`: a recorder that keeps the largest sample it was handed
hears 500 (the master) with the click on, the output 500 + its playback 50 + the click 3. Before, it heard 503.
`./jimos test`: no session's sound or screen changed (86 of 86).

## E334: Play style is now "expression" (2026-12-10, decide lane)

**The decision** (the owner, 2026-12-10, given with the decisions of docs/plans/owner-decisions-2026-12-10.md): what
E283 to E296 called the play style is the expression.

**Renamed.** The types `synth-play-style` and `drum-play-style` are `synth-expression` and `drum-expression`
(`JIM_MODULE_SYNTH_EXPRESSION`, `_DRUM_`; their numbers unchanged, so a module file built before still loads); the
capability and the service `play-style` are `expression` (`JIM_MODFILE_CAP_EXPRESSION`, the same bit;
`config->expression`, `jim_expression_reader`, `jim_expression_changed`, `jim_expression_set`, `_set_curve`,
`_set_tuning`, `JIM_EXPRESSION_*`); the host header `jim/play_style_host.h` is `jim/expression_host.h`
(`jim_expression_host_*`); the core's own names follow (services.c, os.c, audio.c, state.c, the runner). On screen:
"expression", the list "expressions", "no expression", "no expression installed". docs/plans/play-style.md is
docs/plans/expression.md, and the guide, the ADRs, the scaffolds (`jimos module new --kind synth-expression`) and the
generated docs say expression. modules/playstyle's fourth page, which E325 called "expression", is "per-note" (its
tap, its help and `voice.page`), so the word means one thing on a screen.

**Kept.** The MPE names (per-note expression: `JIM_EVENT_EXPRESSION`, `jim_note_expression`, `jim_voices_expression`);
the modules' folders and ids (`modules/playstyle`, `org.jimos.playstyle`, "voice"; `modules/drumstyle`), so a
setup or an installed file still finds them; a sound's chunks (VOIC, VOI2, VOI3, CURV, TUNE, DENV), so a saved
sound loads as before; the log's entries before this one.

**Checked.** No audio golden changed (the host and the module tests; `./jimos test` 86 of 86). The sessions
play_style*.jss are expression*.jss and their goldens expression-*.png: three screens changed, each the word
("synth / expressions" over the list, "no expression" and "sine plays its own way", "no expression installed"),
looked at; the rest are the same pixels under new names (expression-per-note.png was play-style-expression.png).

## E335: Presets hold the expression; shift + T1 is the engines alone (2026-12-10, decide lane)

**The decision** (docs/plans/owner-decisions-2026-12-10.md, 6): "Each synth engine should load a preset and these
settings should live in a preset. If I hit shift + T1 to change engine it just swaps engine and nothing else. If I hit
shift + 1 or shift + 2 etc. that loads a preset which will snap it back to whatever the preset's setting is." The
OP-1 guide v2.2 agrees (5.7: "Shift + T1 changes only the engine; a sound (shift + 1-8) changes all of T1-T4"; 5.2,
p. 9: the engine changed, the envelope kept).

**What was there.** A sound file kept the expression's settings and curve (VOIC, VOI2, VOI3, CURV, TUNE; the drum's
DENV) but not which expression module made them, so a sound loaded played its settings through whichever module the
channel had. A factory preset (and sounds 2-8 before they were first picked, which start as one) carried no
expression, so it kept the channel's. Shift + T1 opened the two-column sound browser, as shift + a number key does.

**Built.**
- **The sound names its expression module**: a new optional chunk, `EXPR` (u8 id length, the id; core/os/src/sound.c).
  Captured for an instrument that plays by the expression (synth and drum); loaded with the sound, the module is put at
  the channel's expression place if installed (else a "missing" log line and the channel's kept), before its settings
  and curve. A sound without the chunk (every sound saved before) names none and keeps the channel's module, as
  before; a JimOS from before skips the chunk. An empty or overlong id is a malformed file.
- **A factory preset holds the expression at its start**: `jim_sound_from_preset` gives an instrument playing by the
  expression the settings a channel starts with (`jim_state_style_initial`), the classic curve of them and equal
  temperament (the drum: the dynamic envelope's start), naming no module. So shift + 1-8 loads a sound whole; sound 2
  picked the first time no longer inherits sound 1's envelope.
- **Shift + T1 in synth and drum mode is the engines** (os.c: `LIST_ENGINES`, `OVER_ENGINE_LIST`), the slot lists'
  kind (the channel's instruments, as the browser's column; the one in use marked; orange scrolls, an orange click uses
  it, blue goes back): one chosen is put at the source alone (`jim_os_put`), its initial values, and the expression,
  effects and modulators stay. The browser is reached with shift + a number key, as before. Help's key row says
  "1: sound | shift: list", as the other T keys.
- **The settings are the sound's**: there is no other set. Choosing another expression module (shift + T2) keeps the
  sound's settings, read the new module's way, as before; the next sound loaded brings its own module and settings.

**Tests.** tests/test_sound_format.c `test_expression_module`: EXPR read back as written (24 bytes more), none without
it, an empty or overlong id refused; a factory preset of sine has the settings at their start, of drumsynth the
dynamic envelope's. tests/ui/presets_expression.jss (new, golden presets-expression-engines.png): the attack changed
to 12 ms, shift + T1 lists the engines, sine chosen: the attack still 12 ms; shift + 2 (never picked): 4.8 ms, its
start; shift + 1: sine and 12 ms; swell chosen on sound 1, sound 2 brings JimOS's own back and sound 1 swell (its
first setting read swell's way, 270 ms). Sessions that reached the browser with shift + T1 (presets, presets_drum,
presets_save) use shift + 1; mpe.jss chooses sine from the engines; expression_pages.jss and m5_pages.jss expect sound 2
to start at the expression's start (voices 8, equal temperament; the release 3.7 s after ten detents), no longer
sound 1's. Goldens changed: the help pages' key row, "shift 1: list" (shell-synth-help, sampler-help, drumsynth-help,
drumsampler-help, drumsampler-cut-help), looked at. No audio golden changed.

## E336: A shift + tempo list: the clocks (2026-12-10, decide lane)

**The decision** (docs/plans/owner-decisions-2026-12-10.md, 7): "A shift + tempo list chooses the clock module, like
every other place."

**What was there.** The tempo key opened the clock's page; the first clock installed filled the place and nothing
chose another. On the tempo page the clock module takes the tempo key (tap tempo) with shift too, and its help showed
the key as the mode's (a tape mark).

**Built** (core/os/src/os.c): a slot list, `LIST_CLOCKS` (`OVER_CLOCK_LIST`), the clock modules after a row "none",
as the masters' (E300): shift + the tempo key from any mode, before any module hears the key (the clock's tap stays
the tempo key alone); the one in use marked, an orange click uses the row's and opens the tempo page, a blue click
goes back. "none" empties the place; the tempo page then says "no clock" and "shift + tempo: clock list" (the masters'
empty page, generalised: `draw_none_chosen`). Help on the tempo page gives the tempo key its own mark
(`JIM_UI_KEY_TEMPO`, the count-in's metronome) and its shift, "clocks". modules/beat is the scaffold's clock
(`jimos module new beat --kind clock`, its id org.jimos.beat), kept as the second clock to choose; not in the default
set, so not shipped.

**Tests.** tests/ui/clocks.jss (goldens clocks-list.png, clocks-none.png, looked at): beat put as a file; shift + tempo
lists none, tempo (in use), beat; beat chosen: its page and its log line; its tempo turned to 125, the core's; back to
tempo, which shows 125; none: the empty page; the list from synth mode too.

## E337: toad's and collage's Blackfin tests skipped while they are reworked (2026-12-10, decide lane)

**The problem.** E328: `test_engine_toad_s0` and `test_engine_collage_s0` took about 125 s alone and over 3 minutes
under `--full`'s load, near ctest's 300 s timeout (they timed out on a loaded machine).

**First built, then replaced.** The tests were split into five shards an engine, about a minute each alone (chords at
32 and at 7, the talk at 32 and at 7, the pressure). Then the owner (2026-12-10): "collage and toad, we're gonna do
some major reworks on those, so skip those tests." So the split is undone (the test files are as they were) and the
two engines' tests run on the host only: `jim_module_test` takes `SKIP_BFIN "why"` (cmake/jim_module.cmake), which in
a Blackfin build registers nothing and says why at configure time. modules/toad and modules/collage use it, with the
owner's words and date beside it, to be removed when the rework lands. Their host tests (the goldens, block-size
invariance) stay in every `scripts/check.sh`: 0.6 s and 0.3 s. Their benchmark rows (bench_instruments) are kept.

**Measured** (this Mac, load average 10-23 from other lanes): `scripts/check.sh --device --full` 5 min 57 s, 145
Blackfin tests, all passed, the longest `bench_os_frame` 180 s, `test_endless_s0` and `bench_tape` 146 s;
`scripts/check.sh --device` with nothing changed 18 s. The `--device` run after the core changes of E331 to E336
(with the shards then) passed first time, its longest `bench_os_frame` 142 s.

## E338: 0.1.5: the six-minute tape, services, every module isolated, expression; the milestone checks (2026-12-10)

`JIM015.OP1` (handed over as `JIMOS-0.1.5.OP1`; package sha256 1ff5fd8d…, 195,466 bytes; gate passed), the
`jimos-os-empty` image from 9667dec plus the version. Since 0.1.4 (E232-E337): every service of ADR 0020, types and
manifest settings instead of flags, every kind isolated with its own stack (E331), the six-minute tape on the storage
(E301-E309), the clock set the normal way (E278), USB power (E277), MIDI and per-note expression (E313-E327), the
expression (E283-E297, E334, E335), the master place (E332), the click after the recorder (E333), the clock list
(E336). The status page's version expectations and `status-system.png` changed with the version.

The release changed the crash path (`crash_entry.S`, the guard pages' misses) and the cache set-up (`cache.c`), so the
milestone checks ran (docs/first-flash.md): `check.sh --device --full` passed (its Blackfin tests; the two status
sessions failed on the version alone and were updated). The four safety nets from RAM each brought the unit back into
the installed 0.1.4 by itself and were reported by the next start: hangtest ("no clean restart: hung"), nmitest (two
NMIs at the 10 s report, the restart reported as a hang, as since E95), crashtest ("misaligned data access" at
0006F5F8, 5 s in), stalltest ("the audio stopped for 2 s"). bursttest: all 20 "burst on" lines `amgctl 01F2` and
`ppi 00080800`; then a restart.

**The unit's modules.** `modules/` held 39 files from the lanes' earlier runs; the release image refused the mixer's
("built for another JimOS"). The default set (`JIM_DEFAULT_MODULES`, 39) was installed fresh with `jimos module
install --target device`, each the unit's copy kept in `build/modules/backup/`.

**Run from RAM** on them: "JimOS 0.1.5 started", no refusal, "live: setup restored", the start screen down at 1800
ms, late 0, cpu 121 per mille with the tape's window filling, stack least free 1452; c4 held 3 s: peak 0BCDCFE2, late
0. Three "less big memory than it asked": the tape's and the recorder's (as since E197) and the mixer's, now loaded at
start.

## E339: the expression pages on the UI kit's blocks (2026-12-10)

The owner: the expression pages "should be using the UI kit". `playstyle` and `drumstyle` drew their whole page
(`draw()`): their own row of labels and values, and four page dots at the top right, a look of their own. Both now
leave the page to the core (docs/plans/ui-kit.md, "Blocks"): `show()` gives each block its words and gauge, `visual()`
the picture above the blocks (the envelope's curve; the notes', with shift the touch graphs; the tuning's twelve notes;
a note's own bend and its pressure; the drum's curve), and `controls()` the page's names as before, so the blocks
follow the page. The page dots are gone: the page shown is the blocks' names, and help names the clicks ("orange:
tuning"). The records (`voice.*`, `drumenv.*`) are unchanged, so every session's values passed as they were; the ten
goldens of these pages changed in their look alone, each looked at. A choice's gauge is a bar (`show()` gives a
position, not a kind of gauge).

## E340: the samplers' pages on the UI kit's blocks (2026-12-10)

The owner (2026-12-10): a module's encoder values are shown with the UI kit's blocks, not hand-drawn label and value
rows. `sampler` and `drumsampler` drew their whole page; both now drop `draw()` and give `show()` (each block's words
and gauge: "0.41 s" with its place in the recording, "ping-pong", "-5", "-7 st", "80%", "-51 db" with the threshold's
travel) and `visual()` (the picture over the blocks). `controls()` still names each page's parameters, so the blocks
follow the page: the sound/kit page's eight (shift: the fine points, the loop start, cents; direction and level), the
sampling page's threshold and gain (blue and green empty, faint), the cut page's sensitivity alone.

- Sampler, sound page: the waveform (or the auto-zoom's part of it) fills the top half, its ends blue and green, the
  loop's start a white line under it, "<- reverse" at the top right when reversed. Nothing recorded: "no sample" and
  its two hints (mic: sample; shift + mic: change input) in the picture, over the blocks.
- Drum sampler, kit page: the waveform, the view bar while zoomed, the 24 keys under it (the key edited yellow). The
  cut page's picture: the recording with the slice lines, the keys a slice goes to, "hits 2 rise +6 db over -18 db"
  and the apply and cancel clicks on one line; the sensitivity is the orange block.
- Sampling (both): the status, the input hint, the meter with the threshold's mark, the time used and its words.

Every record the sessions read (`sampler.*`, `drumsampler.*`, `empty`) is kept, written from `visual()` with the
blocks' words (whichever layer the encoders reach, as E339 did), so every `expect ui` passed as it was. One core
change: the core called a module's `idle()` before a frame only when it had `draw()`; a page of blocks with a
`visual()` needs it as much (module.h: "called once before each frame of its screen is drawn"). Without it the
waveform's columns were never worked out and the drum sampler's cut was never applied (the second cut page was
refused). `idle()` is now called for a module with `draw`, `visual` or `show`, the same test the frame clock's
`animating` already used. The 16 goldens of these pages changed in their look alone, each looked at.

## E341: drumsynth, endless, the arp and the EQ on the UI kit's blocks (2026-12-10)

The owner: a module's encoder values are shown with the UI kit's blocks, not hand-drawn label and value rows. All four
drew their whole page (`draw()`) with a row of their own (looked at first: the drumsynth's eight names and values under
its kit, endless's and the arp's settings in big coloured text, the EQ's six band names and dB under its graph and
"wet 100%" at the top right). As E339 did for the expression pages, each now gives `show()` (each block's words and a
gauge, 0-1000, from its own state) and `visual()` (the picture over the blocks), and the core draws the blocks, the
shift layer's in their place while shift is held:

- **drumsynth:** the kit's 24 keys and the edited key's name; the eight controls are endless (they edit the key played
  last), so `show()` is how their blocks have a value at all ("50 hz", "450 ms", "group 1").
- **endless:** the strip of 32 steps with the blue bar under the step being edited; under it what it is doing ("c4
  e4 g4 recording", "c4 playing") and the pattern's 16 dots, turned by rotate. The crank's block shows the step played
  as "3 of 13" (not "3/13", which reads as a step length); rotate's the turn, 0-15.
- **the arp:** the sequence, now as tall as the picture, and the trigger pattern's 16 dots (new: the old page had none).
- **the EQ:** the spectrum and curve with the bands' dots, in the top half; a band's block says "+1.9 dB" (small: it
  doesn't fit large), the dry/wet "100%".

Every record the sessions and tests read is kept (`drumsynth.*`, `endless.edit`/`steps`/`state`/settings, `arp.*`,
`eq.<band>`, `eq.mix`), emitted from `visual()`, so no `expect ui` changed. The core called `idle()` only for a module
with `draw()`; the EQ's analyser (its FFTs in `idle()`) then never ran and its picture was empty. `idle()`'s contract
is "before each frame of its screen", and a picture over the blocks is its screen: E340's change (a module with
`draw()`, `visual()` or `show()`), found here too, covers it. Eight goldens changed in their look alone (drumsynth-kick,
drumsynth-hat-edited, presets-drum-boomy, splash-drum, endless-chord-held, endless-chords, m5-endless,
m5-endless-notes), each looked at.
On the Blackfin build mkjmod first refused the EQ ("an address in the processor's registers"): computing a band's
`target - POSITION_FLAT` in `visual()`, GCC kept -393216 (0xFFFA0000) in P0, and a P-register load of 0xFFxx high is
what mkjmod's code check refuses. `db_text` now takes the target and subtracts inside, in data registers.

## E342: the computer's sound out of the unit, always; the feedback's rate true again (2026-12-10)

The owner: recording to the tape while the unit is a USB audio interface "results in lots of audio drops and
stutters"; the unit is heard through the Mac, and the computer's sound should come out of the unit "basically just
like a normal monitor" (chosen: always out of the unit, after the master went to the Mac, never recorded; the input
set to "usb in" stays the one way it reaches the tape).

**Measured on the unit (0.1.5, the owner's set, the Mac streaming both ways):**
- The stream to the Mac, 25 s with nothing recorded and then 40 s with a 20 s take recorded (rec + play, a note held):
  no underrun, nothing shortened, no buffer missed on the Mac (`build/usb_record`, Core Audio's time never jumped),
  audio late 0, the take's recording without a gap (the one click, every 2.64 s, was there before and after it). The
  95,485 underruns in the counter were all from before the test: the storm wasn't reproduced.
- **The stream from the Mac: 374,429 of 374,475 packets dropped.** The Mac had the unit as its output; with the
  input not "usb in", nothing took from the ring (E186: only the render's input took). Full (1,014 of 1,024 frames
  waiting), every packet dropped, and the feedback held at its floor: 711,430 in Q14, 43.42 frames a millisecond
  where the codec makes 44.1. The Mac was told, all along, that the unit's clock runs 1.5 % slow while the packets it
  receives say 44.1 kHz: two rates for one device, which Core Audio can only settle by dropping or repeating sound.
- The tape showed "storage full" with the storage almost empty (the tape's chunks 0.5 MB): a write the song's store
  refused for 3 s, said as full (song.c answers -1 for either).

**Changed:** `jim_op1_usb_audio_mix` (usb.c): while the input isn't "usb in", each render adds the computer's sound to
what the unit plays (saturating, under the volume knob), after the master was put in the stream to the Mac, so the
Mac never hears itself. The ring drains every render, so the feedback reports the codec's real rate. The priming
(IN_LEAD before taking, again after a shortfall) is shared with the input's take (`in_ready`). song.c logs which
refusal it was ("write refused, full: room KB N" or "write refused 3 s, room KB N").

To do on the unit: the Mac's sound heard from the unit, the feedback near 722,534 and nothing dropped; the owner's
recording with the Mac monitoring, listened to; the next "storage full", read in the log.

## E343: USB's start of frame served between modules inside the render (2026-12-10)

**Measured (E342's image, the owner's set: bricks, chef, filter, the tape recording, the Mac monitoring):** the
render took up to 721 per mille of its 2.9 ms (2.1 ms); the stream to the Mac had 302 underruns, the Mac's stream in
60 shortfalls, all while playing and recording. The USB interrupt (IVG10) waits behind the render (IVG11, not nested:
E183), and the isochronous endpoints hold two packets, 2 ms, so a render past about 2 ms starves them. E183 measured
renders of 1.3 ms at most; the heavier engines since go past it.

**Changed:** `jim_hal_audio_between()` (jim/hal.h), called by the core after every module's process()
(`jim_module_call_process`, the one place it calls one); a weak default in the core does nothing. The unit's
(usb.c) serves the start of frame there when the render is the level in service (IPEND, PRM rev 2.2 p4-42) and
USB_INTRUSB's SOF bit is set (p26-107, reading doesn't clear it): the handler's body as the interrupt runs it. The
longest USB waits is now one module's process, not a whole render. The main loop's FIFO reads run with interrupts off,
so this never lands inside one (anomaly 05000483). The stack's worst case: 420 bytes free (margin 400).

**On the unit (from RAM):** 30 s streaming both ways at the light set: no underrun, nothing dropped or short, the
feedback 722,478-722,866 (44.1 a millisecond is 722,534), late 0. The owner, with the heavy set: still drops,
"horrible"; shelved for now, the next step to measure where the remaining gaps are (the counters by time, the Mac's
side).

**A RAM run that didn't come back on USB (twice, E342's image and this one):** the image ran (11 minutes of log,
starts of frame 7,360 a second, so the bus was live) but the Mac never configured it. Both times the upload took
29-46 s; the runs that came back took 12-13 s. Not yet understood.

## E344: twin, two pattern sequencers played from the keyboard (in progress, twin lane)

## E345: volume, a utility effect: gain, balance, width, polarity (2026-12-10, volume lane)

The owner: "Utility Effect for volume". `modules/volume` (org.jimos.volume 1.0.0, kind effect, isolated, no
capabilities), from `jimos module new volume --kind effect`, in the default set after halo (the effects lists: turn
10 from drive).

**Controls.** Blue **gain**: on the page's grid of 0-100, 0 is -inf, 1 is -60 dB, 0.8 dB a step to 0 dB at 76 (where
it starts), then 0.5 dB a step to +12 dB at 100 (finer where it is used most); shown "-inf", "-2.4db", "0db", "+12db".
Green **balance**: linear, the far side falling to nothing; at the centre ("centre") both channels as they came.
White **width**, mid/side: 0 % mono, 100 % as it came, 200 % the side doubled ("mono", "150%"). Shift + orange
**invert**: off, left, right, both. Blue, green and white are listed on the effects list.

**The path** (per frame, fixed point through jim/dsp/fixed.h, no 64-bit, no division): `s = (l >> 1) - (r >> 1)`,
`l + k s`, `r - k s` with k = width - 1 (q31_mul_q31), then each channel times a signed factor (gain x balance x
polarity, a quarter of the gain in Q31, doubled twice with saturation). The gain's factor is `jim_curve_exp2_q16` of
hundredths of a dB x 6966 / 64 (log2 in Q16), computed when a parameter changes, not per sample. Each of the three
factors glides 1/128 of the way a sample (2.9 ms) and snaps on when the step rounds to nothing, so a turn neither
zippers nor clicks (a polarity flip passes through silence over those 3 ms). At exactly unity a factor isn't
multiplied, in the gliding loop and the settled ones alike: as it starts, and whenever it is turned back, the sound
passes bit for bit, and the output is the same in blocks of 1, 49 and 64.

**Tests** (`modules/volume/tests/test_volume.c`, host and Blackfin): bit for bit at the defaults and after turning
away and back, in place too; -4.8, -60, +6 and +12 dB within 0.2 % of 10^(dB/20); +12 dB on -6 dBFS clips, never
wraps; -inf is silence; the balance at the right silences the left and passes the right exactly, at right 50 halves the
left; mono within 1 LSB of the mid, 200 % within 4 LSB of l + s, r - s; each polarity; from -inf to +12 dB no sample
steps more than 1/64 of the way and it arrives within 30 ms; no input is silence; the golden hash of every control
moving twice, 0xcf8c2d92, equal in blocks of 1, 49 and 64.

**Rendered** (two sines at -18.1 dBFS, 440 Hz left, 1 kHz right, a setting a second; `tools/audio_stats.py`): as it
came -18.1/-18.1; mono rms -24.0 both, correlation 1.00; 70 (-4.8 dB) -22.9; +12 dB -6.1; right 100 the left silent,
the right -18.1; 200 % peaks -12.0, correlation -0.60 (1.5 l - 0.5 r); both flipped -18.1; -inf silent. No clips.

**Cost** (bench/bench_effect.c, the Blackfin simulator, an instruction-level estimate: a 32-frame stereo block in
place): as it starts 28.2 cycles a frame (900 a block, 3 per mille of the audio budget); +7 dB, left 40, 160 %, right
flipped 74.1 a frame (2371 a block, 8 per mille); the worst block, gliding, 4333 (135 a frame). mkjmod: 6576 bytes
(code 4148), stack: process 36, handle_event 24, visual 912, show 140.

**The page** (tests/ui/volume.jss, six goldens, each looked at): the UI kit's blocks under a picture: the stage, the
stereo image on it in white as wide as the width (a dot at mono), a green ring where the balance stands, and a bar a
channel on the image's ends, blue (orange when its polarity is flipped): the channel's gain faded behind (where a full
scale input would reach, -60 to +12 dB, a faint line at full scale), the sound's level bright in front, followed over
0.19 s so it moves with the sound and stops when the sound stops. Records `volume.left`, `volume.right`.
Adding a module to the default set moved three sessions: module_storage (keep is one further down the effects
list), stack and stack_runs (40 installed, 41 rows); their goldens (stack-foundation, -synths, -all, -runs) changed
by the extra tower and row, each looked at.

To do on the unit: a device check, from the Platform lane: add volume to the synth's effects, play, turn each control
(no zipper or click heard; the picture moving with the sound), and the `display: frames` line for its page.

## E346: Bricks redrawn as isometric towers (2026-12-10, bricksart lane)

The owner: Bricks' picture as isometric 3D towers in the style of the stack page's field of towers, keeping the hand
("I still like the hand"). Bricks stays full art (`draw()`, as drawing.md names it): it has no value rows to move to
blocks; its words (mod decay, mod sustain while turned) are the only text, as before.

- **The picture** (modules/bricks/screen.c): the four operators are toy bricks on a blue plate (the algorithm's), seen
  from above at an angle (2:1 isometric: screen x = x - y, y = (x + y) / 2 - z). A brick resting on another modulates
  it, bricks on the plate are heard, as before; a spanning brick (branch's 1, 3 into 1's 1, 1 into 3's 4) is a long
  brick across its columns. Each brick is a box in its encoder's colour: its top and two front faces filled opaque in
  faded tints (the top 0.375-0.78 of the colour as it sounds, the left 5/8 of that, the right 3/8: depth by tints,
  drawing.md 4), its silhouette and front edges in one 1.4 px stroke as the stack's towers, and its studs (short round
  pegs, octagons) on top: a modulator's one a harmonic, a small one for a fraction, a carrier's 2 x 2 a column. A brick
  stands 5 px above the one under it, so the front studs show between them. The stack's towers are glass (sides
  unfilled); here bricks stand in front of bricks, so the faces are filled (solid fills: their edges under the
  outline). The projection is a fixed one, not the stack's turning perspective camera, so the box is a few lines of
  its own (the faces that show are always the same three) and nothing moved into the UI kit.
- **Motion follows the sound:** a carrier's height is its level (12 px silent, up to 20), a modulator's the depth
  times its envelope (8 px, up to 18), and the faces light as they sound; the hand (unchanged) holds 4 by its top
  right corner and presses it home as the sound gets louder; the feedback loop sits at 4's left corner.
- **Don't draw what doesn't show** (drawing.md, speed 6): a stud is skipped when a brick drawn after it hides every
  corner of the box round it (the line toward the eye, along (1, 1, 1), passes through the brick: what a box hides
  is convex).

**Cost** (bench_bricks, "bricks screen": a frame with eight notes, the stack, everything up, list and 8 strips;
simulator cycles, compiled code): 0.86 M side on, 1.89 M for the first isometric version, 1.77 M with the hidden
studs skipped (of it the list written 0.91 M; 8892 list words of 32768). Studs were 0.87 M of the 1.89 M, the hand
0.22 M, the fills 0.52 M. Against Gears' 2.55 M and the stack's 2.32 M, both at 42 a second on the unit; at the unit's
1.3-1.5x, about 6-7 ms of drawing, under drawing.md's 15 ms.

Goldens (tests/ui/bricks.jss, each looked at): bricks-start, -pairs, -fan, -turned, -decay, -playing changed; new
bricks-branch, -three and -parallel. **Device check** (Platform lane): `jimos do "press synth"` with bricks on the
synth, play a chord; the `display: frames` line's drawing under about 15 ms, 42 frames a second, and `stack: least
free bytes` over 400.

## E347: chord, a note effect adding up to six notes to each note played (2026-12-10)

A new note effect, `modules/chord` (`org.jimos.chord` 1.0.0, in the default set; synth or drum mode, shift + the
sequencer key, "chord"). Each note played sounds with up to six notes added, each at its own interval (-36 to +36
semitones, 0: that note is off) and its own velocity, a share of the played note's (1-100 %, rounded, never 0). It
starts as a major triad (+4, +7, full velocity), so choosing it does something at once. No capability: it needs
no service.

- **Controls** (all eight endless: the module keeps the twelve values, and `save()`/`load()` keep them with the
  setup, 12 bytes, state version 1). Two pages, as the expression pages page (E295): an orange click goes on, a
  blue click back, and the page is the first again whenever it is opened (`controls()` gives each page's names
  and taps, so help and the blocks follow it).
  - *notes 1-4*: blue, green, white, orange turn notes 1-4's intervals ("interval 1".."interval 4"); with shift,
    their velocities ("velocity 1".."velocity 4").
  - *notes 5-6*: blue and green turn notes 5 and 6 the same way; white and orange name nothing (faint blocks).
- **Its page** is the kit's blocks (`show()`: "+7", "-12", "off", "60%") under `visual()`: the chord on a line of
  pitch, -36 to +36 across, the note played a white bar in the middle, each added note a bar at its interval as tall
  as its velocity, in the colour of the encoder that turns it (the other page's notes at 0.375 of their colour), a
  tick at each octave, "notes 1-4" small and dim at the top left. Records `chord.page`, `chord.notes` ("+4 +7"),
  `chord.note1`..`chord.note6` ("+4 100%", "off").
- **What a note-off ends.** Each note played (by number and id) keeps the notes it gave, so its note-off ends
  exactly those, whatever was turned meanwhile. Overlapping chords sharing a note (C's G and the G played): the note
  is struck again from the second (the instruments' voices release every voice of a note at its note-off, poly and
  mono alike, `core/dsp/src/voice.c`), so its note-off goes out only when the last chord holding it is released. One
  note never gives the same note twice (two added at one interval sound once, at the first's velocity); notes
  outside 0-127 are left out. The same note played again before its note-off ends the first chord, then starts the
  second. A note-off for a note it didn't start passes as it came. 32 notes held at most (one more ends the oldest).
- **The note's id** (`JIM_NOTE_ID`, MPE) goes with every note it gives, so its own bend and pressure move the whole
  chord; shift (`param`) is kept too.
- **More than a chunk's 16 events** (`JIM_NOTES_MAX`: three notes at once with six added is 21) wait in a queue of
  128 for the next chunk, in order. A stop (the effect off, swapped, removed: one `notes()` call flushes then)
  forgets everything and passes `JIM_EVENT_STOP` on, which every instrument answers by releasing every voice: one
  event, where the note-offs could need more than the flush's 16.

Tests (`modules/chord/tests/test_chord.c`, host and Blackfin simulator): the triad; six notes with their
velocities and pages; the ranges and duplicates; overlapping chords; ids; the queue past a chunk, the oldest
ended, a stop; save and load (bad data refused); a scripted session (turns while held, shared notes, an id, a stop)
as a golden hash (0x1fb0b642, its events printed and checked by hand), the same at chunks of 1, 7, 14, 32 and 64
frames, the same order at 1, 2 and 5 events a chunk, and nothing left sounding by an instrument's rules. Session
`tests/ui/chord.jss` (sine): the page, shift's velocities, the second page, help, intervals turned while c4 is held
and then silence after its release, two overlapping chords released in turn and silence. Goldens chord.png,
chord-shift.png, chord-page2.png, looked at. Adding it and the key to the default set changed two goldens in the
count alone, each looked at: m5-sequencers (the list: endless, arp, chord, key) and stack-all (two more towers);
`stack.jss` and `stack_runs.jss` count 42 installed and 43 rows.
`scripts/check.sh --device` on a machine at a load average of about 100 (other lanes' checks) timed out five unrelated
Blackfin tests at ctest's 300 s (gears_s2, opto, filter, chef_s0, endless_s0); each passed run alone in bfin-elf-run.

Benchmark (`bench/bench_time.c`, simulator estimate, compiled C): six notes added, a note started and
the one before it ended every 64-frame chunk, `handle_event` and `notes()` together: mean 3,669 cycles, worst 3,670,
0.63 % of a chunk's time (580,498 cycles at 400 MHz). That is the busiest it gets, and only on a chunk where a key
moves; a chunk without one costs `notes()`' empty queue alone. Most of it is the held-note search (a released note's
seven notes each looked for among those still held).

Device check (for the Platform lane): install the default set, synth mode, shift + seq, orange to "chord", an orange
click. Hold c4: c, e and g sound. Turn blue while holding, let go: all three stop. Hold c4 and g4, let go of c4: g's
chord (g, b, d) still sounds; let go of g4: silence.

## E348: key, a note effect keeping every note in a key (2026-12-10)

A new note effect, `modules/key` (`org.jimos.key` 1.0.0, in the default set; shift + the sequencer key, "key"). Every
note played is moved into a key. No capability.

- **Controls** (host-kept choices, so the sound keeps them as any parameter): blue, the root (c to b); green, the
  scale: major, minor, dorian, mixolydian, lydian, phrygian, locrian, harmonic minor, melodic minor (rising), major
  and minor pentatonic, blues (0 3 5 6 7 10), chromatic (every note as played); white, the snap: nearest (halfway
  between two notes of the key goes down), down, or up. A note that would leave 0-127 goes the other way. Orange and
  the shift layer are unused. Its header's names are `JIM_INKEY_*`, apart from `jim/input.h`'s `JIM_KEY_*`.
- **Its page** is the kit's blocks under `visual()`: an octave of keys from c, the key's notes lit, the root blue (blue
  turns it), the others green (green chooses the scale), the rest at 0.375 of green; under each note outside the key,
  white's way ("<" or ">"), in white. Records `key.notes` ("c d e f g a b") and `key.moves` (".<.<..<.<.<.").
- **What a note-off ends:** each note played keeps the note it gave; overlapping notes giving one note (c and c# in
  c major) are handled as the chord's: struck again, ended with the last holder. Velocity, id and shift are kept.
  The same queue, stop and pass-through as the chord's.

Tests (`modules/key/tests/test_key.c`): every note 0-127 in every root, scale and snap against a reference written
from each scale's notes as a list (not the module's masks), hashed as a golden (0x03ef2ccf); a few by name; a note-off
after the key changed; overlaps and ids; the queue, the oldest ended, a stop; the same events at any chunk size and
at one event a chunk. Session `tests/ui/key.jss` (sine): c sharp played in c major sounds c (261.6 Hz, by MIDI: a
sharp can't be written in a session, `#` starts a comment), snap turned to up while it is held and then silence;
then d; a minor pentatonic, f down to e (329.6 Hz); chromatic as played. Goldens key.png and key-a-minor-pent.png,
looked at.

Benchmark (`bench/bench_time.c`, simulator estimate): a note started and one ended every
chunk, in the major pentatonic (the farthest a note moves): mean 638 cycles, worst 721, 0.11 % of a chunk.

Device check: shift + seq, orange to "key", an orange click. Play c#4: c sounds. Turn white to up: c#4 gives d.

## E349: a stolen voice fades before its note starts (no more pop at the voice limit) (2026-12-10)

The owner: "when a voice gets cut off because of the limit it pops out, a digital pop". In poly, a note with no free
voice takes the oldest (released first, else held). The shared voice (core/dsp/voice.c) reset that voice's envelope
to 0 and reported JIM_VOICE_STARTED at once; every engine then reset its oscillators' phases and its level ramp to 0
at that frame. A voice still sounding at full level stepped to silence mid-cycle: a pop.

**Changed:** a voice taken from a note still sounding is the new note's at once (note, id, pitch, velocity, its
expression cleared by age as before: MPE's start values arriving just after the note on still land), but its sound
fades first. Its next tick returns level 0 (each engine ramps its level linearly across the tick, 32 frames, 0.73 ms)
with its old phases running at the new pitch; at the tick after, `jim_voices_tick` starts its envelope and returns it
with STARTED | TRIGGERED, and every engine on the shared voice (bricks, belt, sine, sink, hottub, toad, sampler,
fabric, gears, collage) now follows that mask as it follows an event's. A key up during the fade: the note starts and
releases at once. A stop or fewer voices during it: nothing starts (the voice silenced where it is). A stolen note
starts at most two ticks (1.45 ms) late; a note on a free or silent voice exactly as before. `jim_voices_tick` now
returns the mask (it returned nothing); the voice code is linked into each module, so no ABI changes.

**Measured** (test_engine_sine's new `test_steal_no_pop`: eight notes held, a ninth steals the oldest at a frame
where it is at its peak): the steepest step between two samples near the steal was 4.7 times the eight notes' own
steepest with the old code (0x05AA630E against 0x01322DCB), 0.65 times with this (0x00C7BBB1). test_voice's
`test_steal_fades` checks the order (silent tick, then started), the key up and the stop.

**Goldens:** the chords scenario steals voices (from 2.03 s: the renders before and after are equal to that frame and
differ after it). Its hash changed for sine, gears, sink, hottub, bricks, toad and collage, and for every effect's
test through gears' chords (halo, filter, chef, moon, opto, reverb, delay, eq, drive). Host and the Blackfin simulator
agree on each new hash; block sizes 1, 7, 16, 32, 64 and 512 agree.

## E350: the mixer's keys: orange the level, white the pan, blue and green the sends (2026-12-10)

The owner: "Orange should be volume on mixer, white pan", and the two effects sends from the mixer screen (blue send
1, green send 2, chosen 2026-12-10). The chosen track's level moves to orange (encoder 4), its pan to white (3); blue
and green are its sends to the master's two send effects, 0-99, kept and saved (state version 2: the sends after
version 1's bytes; a version 1 save still loads, its sends 0). They are heard once the send effects are built (the
plan's phase 3). The strip: the level's tick and its number orange, the pan's mark white, and two thin bars either
side of the meter for the sends (blue left, green right), lit on the chosen track. Records `mixer.send1.N`,
`mixer.send2.N`. Goldens: m5-mixer (the new colours and the sends, looked at); m5-mods-none (the T4 icon's rays,
which burst every 512 ms, caught at another moment: the session's two extra turns moved its time).

## E351: the loop's length in bars, inside its icon (2026-12-10)

The owner: "show loop length below loop icon? inside loop icon? make loop icon a little wider to fit it inside"
(chosen: bars, 2026-12-10). While the loop is on, its icon is drawn as a frame open at its top left with the arrow
there and the length inside, to a tenth of a bar ("1", "3", "2.5"; the bar is the clock's, or the tape's default
tempo's), the icon as wide as the number needs (at least its old 14 pixels); the count-in's and bounce's icons move
along. Off, nothing changes. Record `tape.loop_bars` ("none" while off). tape_features checks 1 bar and 3; a new
golden, tape-loop-bars, looked at (zoomed: the frame, the arrow, "3" inside).

## E352: bend glide, the time a bend takes to arrive, in ms or synced to the tempo (in progress, bendglide lane)

## E353: the tape in stereo by pairs: two neighbouring tracks linked, recorded left and right (2026-12-10)

The owner (decided, tape.md: "Eight mono tracks stay. Stereo is two tracks linked and panned hard left and right"):
a stereo toggle for each pair of neighbouring tracks, 1-2, 3-4, 5-6, 7-8. Built in the simulator; no unit used.

**The gesture.** Hold a track key and press its neighbour's: T1 + T2 links tracks 1-2, T3 + T4 3-4, with shift 5-6 and
7-8; the same again unlinks them. The first key held keeps its track chosen. A pop-up, "tracks 1-2 / stereo" (or
"mono"), for a second. The guide (v2.2) has no stereo tracks; its tape uses chords of two keys (rec + play, stop +
left/right), the two keys are the two tracks, and nothing used the chord before. Help's notes: "hold a track key,
press its pair's: / a stereo pair (1-2, 3-4, 5-6, 7-8)". A track key let go on another page isn't held here (the
held keys are cleared when the page is shown or hidden).

**The tape** (modules/tape/tape.c).
- Recording onto either track of a linked pair records the live sound's left into the odd track and its right into
  the even one (a mono track still records the sum); with a bounce each side gets the tape's own side but the pair.
  Linking or unlinking during a recording ends the segment there and goes on as the new kind.
- In the pool a pair's recording is its two sides interleaved (left on even samples, right on odd), from the one
  append point as always, so the window, the chunks, the keeps and the storage format are unchanged. Each track gets
  its own segment, `wide`: tape sample p is pool sample base + 2p. `wide` is the byte that was the segment's padding,
  0 in every table written before (old songs load as they were; `table_ok` refuses a value above 1). Everything that
  turns a segment into pool samples follows it: the cursors (a chunk holds half as many of a wide segment's
  samples), the fades, a slide, the window's wants, the chunks a table uses, the lanes' peaks (a chunk's peaks are
  both sides': both lanes draw the louder). The main loop's `final` keeps the last 2 x 128 pool samples of an open
  pair's recording back, where its fade-out may still write.
- The edits act on both tracks: lift (`clip_multi` 2, a pair's clip, dropped back onto the chosen track's pair), drop
  (a mono take dropped onto a linked pair goes on both), split, join, slide (both as far as both can go), erase.
- Alone (no mixer) the tape plays a pair hard left and right itself, as the mixer does.
- The screen: a bracket between the pair's numbers and its lanes (orange while it is the pair chosen), both numbers
  orange (red recording), the recording drawn on both lanes. Recorded: `tape.stereo` ("1-2 7-8", "none").
- Settings version 2 (25 bytes: the pairs' bits after version 1's 24); version 1 still loads, with no pairs.

**The tracks service** (core; ABI 1, appended as E302's song was). `jim_tracks_status.stereo`, the byte that was
`reserved[0]`: bit p, tracks 2p and 2p + 1 a pair. The multitrack's table gets `link` at its end
(`jim_tracks_link(tracks, bits)`): set at once for a privileged tape, an ask (`JIM_ASK_TRACKS_LINK`, taken after the
call from the main loop; only from a module of kind tape with the capability) for an isolated one, which also sets
the isolated tape's copy. Every other module's table has `link` null. 0 when no multitrack is placed. The tape asks
when a pair changes and, from `background()`, whenever the state isn't what it holds (after a load). New table:
`multitrack_table` (the tape without storage), so the read-only table stays read only. `tools/stack_calls.json`:
`link`'s two targets.

**The mixer** (modules/mixer/mixer.c). A pair plays hard left and right at unity each side (its odd track left, its
even right), so a pair recorded from the live sound plays back as it was heard; the gains are aimed again, and ramp,
when `stereo` changes (process() sees it). Orange on either track moves both levels to the turned one's value.
**White is the pair's balance**, chosen over disabling it: kept in the odd track's pan (which it takes back when
unlinked; the even track's own pan waits), the far side falling linearly (x 328/16384 a step, no division) to
nothing at either end, the near side at its level. The two strips lit together, joined by a bracket under their
numbers, one balance line across both with "l" and "r" at its ends; the controls named "level 1-2", "balance 1-2".
Recorded: `mixer.balance.N`, `mixer.stereo`; a pair's `mixer.pan.N` is "l50"/"r50". The sends stay each track's.
Its save is unchanged.

**Tests.** test_tape: a pair records left and right from distinct sides (the right the left's negative), recorded
onto the second track, played alone (the outputs) and lent (tracks 1 and 2), unlinked then a mono track records the
sum (silence); reversed; overdub adds per side; every edit on both (7-8 with shift); saved and loaded (version 2,
version 1, the core told at `background`); a song: twelve seconds of a pair (24 s of pool through a nine-second
memory), every sample of both sides right, and again after a restart. test_mixer: a pair hard left and right, the
balance from the odd track's pan, both levels from either, the balance linear and silent at the end, 3-4 still
centred, unlinked back to the tracks' own pans. tape.jss's help expectations (21 lines now). A session,
tape_stereo.jss, through the shell and the core (the tracks service's `link` to the mixer): link, record, both takes, 7-8
with shift, the mixer's pans, levels and balance, unlink. Goldens looked at (zoomed): tape-stereo-linked (the
pop-up), tape-stereo-recording (both lanes red, the bracket), tape-stereo (both pairs' brackets), mixer-stereo (1-2
lit as one, its bracket, its balance line with l and r; 7-8 joined, dim). Golden hashes unchanged (the tape's, the
mixer's 0x18961c15).

**Cycles** (bench_tape, a 64-frame block, Blackfin simulator: an instruction-level estimate; compiled code). The first
version read every track through a cursor that shifts by its segment's `wide`, and kept the recorded tracks' and the
pairs' sums in the track loop: playing cost 22 % more with no pair at all (62,484 to 76,594). Now the track loop
has two forms, chosen a block: the plain one (no pair linked, no wide segment on the tape, `any_wide`, and no
bounce), which no longer looks for the recorded track either (only a bounce needs it), and the full one, which keeps
the tracks' values and finds the recorded ones and the pairs' sides after.

| | before (E351) | after |
|---|---|---|
| stopped | 6,065 | 6,019 |
| stopped, its tracks lent | 6,996 | 7,624 |
| playing | 62,484 | 58,909 |
| playing, its tracks lent | 69,509 | 67,944 |
| recording | 87,462 | 86,621 |
| counting in | 6,701 | 6,806 |
| running down | 62,436 | 58,838 |
| playing, four stereo pairs (new) | | 77,138 (132 per 1000 of the CPU) |
| recording a stereo pair, its tracks lent (new) | | 119,286 (205 per 1000) |

The lent stopped tape's 628 more (10 a frame) is the compiler's layout of the larger function; not chased. A pair's
recording costs what it does (two sides written, both tracks' old sound read); measure on the unit with the owner.

**Device check** (Platform lane): link 1-2 on the unit (hold T1, press T2: the pop-up), record from the line input
with a stereo source, play back through the headphones: left in the left, right in the right; the mixer page: 1-2
joined, white moves the balance; `jimos log` shows no `late`.

## E354: fine adjust, an encoder held down while it turns (2026-12-10)

The owner: click and turn for fine adjust wherever an encoder has no click action, not in the help (the player finds
it). The core's page values were whole numbers 0-100, with nothing between to step to, so they are now 0-1000
(`JIM_OS_VALUE_MAX`, `uint16_t`), a detent 10 (`JIM_OS_VALUE_STEP`) and, with the encoder held down, 1. The shown
value is still 0-100, rounded, and gains its tenth while the encoder is held and the value sits between steps
("0.3"). The fine turn applies on a module's page (not to a control whose module declares a tap, nor to white on a
stack's page, whose click is on/off) and on a stack list's rows. Choices stay one a detent.

A module's initial values start on a whole step, as before: every engine and effect sounds and draws exactly as it
did (88 sessions; the first try, starting on the nearest thousandth, moved 17 sessions' screens and moon's time from
367 ms to 372 ms). A preset's values keep their thousandth on the screen (they were always sent exactly): sounds-2's
bell level 26000 is 79.3 now, five turns 84.3, its bar a column longer (golden updated, looked at). controls.jss
checks the fine turns on the probe's green (0.3, 0.2, back to whole steps after the release, 1.2 held again) and that
shift + blue, which has a tap, still turns whole steps.

## E355: text entry, a UI kit component, first used to name a preset when it is saved (in progress, textentry lane)

## E356: follower, a modulator moving its target by the loudness of a tape track or the live sound (in progress, follower lane)

## E357: the mixer's two FX sends: the master's send effects and the sends service (in progress, main lane)

## E358: mute scenes: shift + a held T key in mixer mode plays only that scene's tracks (in progress, main lane)

## E359: M1 and M2, the master's two snapshots (in progress, main lane)
