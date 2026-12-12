# Rules for hand-written assembly, checked

**Status:** a plan, proposed 2026-12-08 (the owner chose it from Open-XY's ideas, where every hand-written routine is
checked before it is built). Not started.

## Why

Assembly can break the compiled C around it and still pass its own tests:

- an `L` register (a circular buffer's length) left non-zero makes every compiled function that later addresses
  through that `I` register wrap, the core's audio interrupt included;
- a hardware loop left armed, or a changed rounding mode (`ASTAT`'s `RND_MOD`), changes what later C computes;
- stack nobody counted breaks the stack limit ([audio-stack.md](audio-stack.md)).

We keep these rules by hand today, and keep them well: `core/dsp/src/bfin/fft_pass.S` (the one kernel left; the two
before it were removed unused, 2026-12-12) documents the calling convention and its registers, leaves every `L`
register zero, and is tested bit for bit against its C version (`tests/test_fft.c`). This plan writes the rules down and has a
script check them, before module files (ADR 0016) bring assembly we didn't write.

## The rules

Each routine in `core/dsp/src/bfin/` (and, later, a module's own):

1. **Declares itself** in a comment line the checker reads:
   `@jim-asm symbol=jim_fft_stage_half_bfin stack=8 reference=jim_fft_stage_half_portable test=tests/test_fft.c`.
   `stack` is the most it pushes below its caller's SP, a multiple of 4.
2. **Has a C reference that defines it.** The routine computes exactly what the reference does for every input its
   precondition admits; the named test compares them bit for bit in the Blackfin simulator
   (`scripts/check.sh --device`). The test must name both functions.
3. **Follows the calling convention:** arguments in R0–R2 and from `[SP + 12]`; R4–R7, P3–P5, FP and SP preserved;
   every `L` register zero on return; no hardware loop left armed; `ASTAT`'s rounding mode as found.
4. **Uses only ordinary instructions:** no `RAISE`, `EXCPT`, `IDLE`, `CLI`, `STI`, returns other than `RTS`,
   `TESTSET`, cache or system instructions, no writes to `CYCLES`, `SYSCFG`, `SEQSTAT`, `USP` or the return registers,
   and no memory-mapped register's address built as a constant.
5. **Moves SP only by push, pop, `LINK`/`UNLINK` and `SP += constant`**, so the checker can measure its depth, and
   makes no call through a pointer.
6. **Sections:** `.text` and `.rodata` only (`.data` or `.bss` only if declared), one global symbol, the declared one.

## The checker

`tools/check_asm.py`, run by `scripts/check.sh`:

- reads each declared routine and checks rules 1, 3 (L registers set to non-zero are set back to zero on every path
  to `RTS`; `ASTAT` written only when saved and restored), 4, 5 and 6;
- measures the stack each path pushes and fails if it exceeds the declaration;
- checks that the named test exists and names both functions.

It checks the routine's shape, not what it computes: the reference and its test do that. A rule it can't check
statically (a loop left by a jump with its count not cleared) is left to review and said so in its output.

**Not covered:** the system code (`platform/op1/src/crt0.S`, `crash_entry.S`, `platform/bfin-sim/crt0.S`), which must
use system instructions, and `bench/` (never shipped). Each is listed as exempt in the checker, by path.

## Unchanged

New assembly kernels are still measured on the unit (AGENTS.md, "Performance claims"): the simulator's cycles held
for compiled code in L1, not for a hand-written kernel (E11).

## For modules

`jimos module build` (ADR 0016) runs the same checker over a module's assembly. It catches honest mistakes at build
time; it is not a defence against hostile code, which the unit can't verify when it loads a file. That is the
isolation plan's job (M4.6).

## Done when

Both kernels carry their declarations and pass; the checker fails on each rule broken in a test file of bad routines;
it runs in `scripts/check.sh`.
