# L1 memory: what the core can and cannot touch

Confidence labels: **verified** (we observed it), **documented** (vendor or
well-sourced community docs), **inferred** (our reasoning; treat with care).

## Rule: never read or write L1 instruction SRAM with ordinary loads or stores

L1 instruction SRAM (from `0xFFA00000`) is fetch-only for the core. A normal
data load from it raises a data access exception.

- op1-sdk hung a real OP-1 this way: its L1 dump feature copied `0xFFA00000`
  with `memcpy` and the device locked up. The fix reads through the
  `DTEST_COMMAND` / `DTEST_DATA0/1` registers (8 bytes per command, `CSYNC`
  around it, interrupts off), as Linux does in
  `arch/blackfin/mm/isram-driver.c`. *documented ([op1-sdk
  lessons.md](https://github.com/BertBrandstifter/op1-sdk/blob/main/docs/lessons.md),
  2026-11-15)*
- Writes need the same path or memory DMA; a plain store is not a way to put
  code into L1. *inferred (same hardware restriction; not yet tested by us)*
- L1 data banks A/B (`0xFF800000`, `0xFF900000`) and the scratchpad take
  normal loads and stores. *documented (same source)*

## Why our tests will not catch it

Our simulator target links everything into flat memory at `0x1000`
(`platform/bfin-sim/sim.ld`), and op1-sdk found that a simulator mirror of
L1 instruction memory hid exactly this bug. A test passing in `bfin-elf-run`
says nothing about L1 instruction access.

## Consequences for JimOS

- **M1.2 (`JIM_HOT`):** hot code gets into L1 instruction SRAM either by the
  boot loader writing it there (LDR blocks addressed to L1) or by a startup
  copy that uses memory DMA or DTEST. Never `memcpy`, never a pointer store.
- **E6 / M2:** the plan of loading into SDRAM and copying hot code to L1 at
  startup must use one of those two paths; the copy routine needs its own
  emulator test before hardware.
- Code review: any data pointer into `0xFFA00000`–`0xFFAFFFFF` is a bug until
  proven otherwise.

## The instruction cache and code in SDRAM (E95)

- **L1 code:** 0xFFA00000-0xFFA0BFFF (48 KB) is SRAM, holding the audio path
  and the code that turns the cache off. 0xFFA10000-0xFFA13FFF is the
  instruction cache (`IMEM_CONTROL` 0x7, as the stock application runs).
  Nothing is loaded there. TE-BOOT's INIT loads its own code there, as SRAM,
  so the cache is off at every reset. JimOS turns it off before every restart
  and hand-over, and the watchdog's NMI does the same on a hang (E95).
  *verified*
- **Code off the audio path is in SDRAM:** `.text_sdram`, 0x00040000 (above
  TE-BOOT's second stage, 0x00000004-0x00029294, below `.bulk`). It is in
  direct `CALL` reach of L1, and checked against its build checksum at start.
  *verified*
- **A module's code off the audio path** (drawing, help, menus) is marked
  `JIM_COLD` (`jim/module.h`) and goes to SDRAM. Never mark anything
  `process` calls.
