# ADR 0019: Loaded modules run isolated: user mode, CPLB windows, a timer budget

**Status:** proposed 2026-12-08, for the owner's review (the owner: "Loaded code needs a safety rule ... we should
do the work to make sure that these modules are safe ... I want modules to be super performant"). With it, SAFETY.md
S10 (proposed). Built and tested on the unit: E220.

## Context

ADR 0016 makes every module a package and the loader (ADR 0018, the loader lane) lets one come from the disk or
over USB. A built-in module is reviewed with the image; a loaded one is not, yet it would run as the core's code:
supervisor mode, every MMR in reach (the NAND controller, OTP, the I2C and the pins), every byte writable. One bad
pointer would be enough to break either of SAFETY.md's goals, and one bad loop would stop the audio.

The Blackfin has what it takes to fence it (manuals: PRM = Blackfin Programming Reference rev 2.2, HRM = ADSP-BF52x
Hardware Reference rev 1.2):
- **User mode** (PRM ch. 3, pp3-2 to 3-4): the core is in it only while no event is in service (IPEND, bit 4 aside,
  zero; Table 3-1). There, any MMR access (0xFFC00000 up) is an exception (p3-4), and the protected instructions
  (RTI, RTX, RTN, RTE, CLI, STI, RAISE, IDLE; p16-3) are EXCAUSE 0x2E (Table 4-13, pp4-77 to 4-79).
- **CPLBs** (PRM ch. 6): each data entry has a user-read and a user-write bit (DCPLB_DATA, p6-63, Fig. 6-24). A user
  write to a page without CPLB_USER_WR is EXCAUSE 0x23; DCPLB_STATUS and DCPLB_FAULT_ADDR (0xFFE00008, 0xFFE0000C;
  pp6-67, 6-69) say which access. Entries must never overlap (0x27). A miss is EXCAUSE 0x26, served by the core's
  handler (crash_entry.S), tens of cycles plus the refill.
- **The core timer** (HRM ch. 11): TCOUNT counts core clocks down and interrupts at IVG6 (IVTMR), which nothing else
  uses. It is the budget.
- **Entering user mode** is an RTI from the last level in service, with RETI the module's address (p4-50: RTI clears
  the highest-priority IPEND bit). **Getting back** is an event: an exception (EXCPT, a fault) or an interrupt.
  A level is rebuilt with RAISE, taken before any user code runs again (p4-82, "Deferring Exception Processing").
- **CYCLES** is writable in user mode (p21-29).

## Decision

A loaded module's callbacks (its process, its idle, its draw) are each an **isolated call**
(`platform/op1/src/isolate_entry.S`, `isolate.c`), through a small seam in the core (`jim/isolate.h`: the platform
gives `jim_isolation_ops`; without it, in the simulator and on the host, a call is direct).

1. **The call.** `jim_op1_ucall` checks the levels in service (IVG15 the main loop, one handler, or both), saves
   them, arms the core timer with the budget, masks everything but IVTMR and the way back (and, from the main loop,
   what the main loop had), puts the arguments in R0-R2 and on the module's stack, sets RETS to a return stub
   (`EXCPT 15`), clears L0-L3, LC0 and LC1, and RTIs out of each level in service into the module, in user mode.
2. **The way back.** A return is the stub's EXCPT 15; a fault is any other exception taken in user mode
   (crash_entry.S sends both to `_jim_op1_isolate_exc`); an overrun is the timer's interrupt. Each records why in
   the call's frame, stops the timer, repairs CYCLES if the module moved it, and RAISEs IVG15, then (for a handler's
   call) IVG14, which rebuild the levels the call left: IMASK and IPEND[4] make IVG14 behave as the handler's own level
   did. Calls nest (a main-loop call interrupted by the audio's): the outer call's countdown goes on, less the inner
   call's time.
3. **Memory.** No page of the core's is writable in user mode (cache.c: every data CPLB without CPLB_USER_WR). A
   module's state, exchange buffers and two 1 KB stacks (one for the audio path, one for the main loop) live in its
   4 KB window in the isolation arena, with up to two 1 MB windows of bulk memory; DCPLB entries 12-15 hold the
   current module's windows, written only when the module changes. The windows are cached, write-back, like the
   core's own SDRAM page (E171). The core reads them through a 1 KB page the miss handler maps in entry 12.
4. **Code.** The module's code is readable in user mode through the ICPLBs (its SDRAM, and L1 code for the stub).
   It can read the core's memory but not write it.
5. **A fault or an overrun** marks the module dead (never entered again: the call returns -1 to the core at once),
   and the main loop's `jim_isolate_service` names it in the log and on screen ("bad_write stopped: wrote outside its
   memory (FF800078) at 000B41E2") and calls the unload hook (the loader's `jim_os_module_unload`).
6. **Services.** A loaded module reaches the OS only through the export table. A service is a plain function call, so
   it runs in user mode too: pure ones (DSP, fixed point) just work; one that writes the core's state or hardware has
   to become a request the core takes after the call (ABI 7's "ask, the core decides"), or a trap. Until that lands,
   the loader exports only pure services to isolated modules.
7. **Static checks** of the `.jmod` before it loads (no protected instruction in its code, no MMR constant, its
   relocations inside its own sections) are the first line: they name a bad module early and cheaply. They are not
   the protection: an address computed at run time (a pointer plus an offset from the audio) gets past any of them.
8. **Built-in modules stay in supervisor mode**, called directly: they are reviewed with the image.

## Costs (the unit, E220; core clock 400 MHz, one block of 128 frames = 1.16 M cycles)

| What | Cycles |
|---|---|
| an empty callback, isolated, from the audio path (same module again) | 800 min, 810 mean |
| the same after another module (its windows put in) | 765 min, 863 mean |
| the same, called directly | 1 |
| an empty callback, isolated, from the main loop | 666 |
| a gain over 128 frames, isolated / direct, mean | 3430 / 1763 |

About 800 cycles a call, 0.07 % of a block; 20 isolated calls a block cost about 16 000 cycles, 1.4 %. A module's own
code runs at full speed: its loop is the same instructions from the same cache. What costs is getting in and out
(three events and their pipeline refills, the timer's MMR writes) and, for a module whose working set is small, the
windows' cache lines it shares with the core.

## The question for the owner: speed or isolation

The owner wants a loaded module to run as fast as a built-in one. The loader lane's plan (ADR 0018) gives a loaded
module the built-ins' treatment: its state given by role, in L1 when it fits (ADR 0013), its callbacks called
directly. That can't be had with isolation:
- **L1 state.** A user-writable window in L1 data would need its own CPLB entry inside the L1 bank's, and entries
  can't overlap (PRM p6-63, EXCAUSE 0x27). The windows are cached SDRAM: a module's state is in the cache after its
  first block (E156: cached SDRAM within a few percent of L1 for a block-sized working set).
- **Direct calls.** About 800 cycles a call against one.

So, three choices:
- **A. Isolated, always** (this ADR): every loaded module is fenced; 1.4 % of the audio for 20 calls a block, its
  state in cached SDRAM.
- **B. Trusted by the owner's choice:** a loaded module the owner marks trusted (signed, or by hand) loads as a
  built-in; others isolated. Fast where the owner chooses, safe by default.
- **C. Never isolated:** as fast as a built-in, and SAFETY.md's goals depend on every `.jmod` being right.

This ADR proposes **A, with B as a later step** if a module's measured cost calls for it.

## What it doesn't cover

- **Hardware errors** (IVHW: a bus error from a bad address in an allowed page) are not exceptions; they still go
  to the crash path and restart the unit. A module can't cause one with the CPLBs as they are (its windows are real
  memory), but this is the next hole to close.
- **DMA.** Nothing DMAs into the arena; a service that started DMA for a module would have to check its target.
- **The arena's placement** (0x03C00000 in the test image, 4 MB) is the loader's and the memory plan's to set
  (docs/memory.md); the DCPLB rotation for the core's own SDRAM pages now ends at entry 11.
- **The instruction side:** a module may jump anywhere readable in user mode, including the core's code; it then
  runs the core's code in user mode, with the same fences. ICPLB user-read bits could narrow this to its own code.
- **Denial of service by anomaly 05000443** (IFLUSH at a loop's end stalls the core): a static check refuses IFLUSH.
