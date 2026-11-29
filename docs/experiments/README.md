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

## E6 (planned): Does TE-BOOT accept a plaintext application?

Build a minimal JimOS image (no encrypted blocks, SDRAM only, then copy hot code
to L1), place it in an op1emu NAND image as `OP1_vdk.ldr`, boot through the real
TE-BOOT and observe: runs, rejected, or decrypted into garbage. Needs NAND
provisioning (op1emu `tools/provision_nand.py` and `mkyaffs2`). Decides the
hardware path for M2.
