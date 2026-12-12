/*
 * The crash report's entries (crash.h, E69): the exception (EVT3) and hardware-error (EVT5) vectors. Each saves
 * the registers into jim_crash_regs without touching the stack (it may be what failed: USP, unused in supervisor
 * mode, holds P0 meanwhile), moves SP to a stack of its own, and calls jim_crash_handle, which records and
 * restarts. Layout of jim_crash_regs: R0-R7, P0-P5, SP, FP, ASTAT, RETS, RETX, RETI, RETN, SEQSTAT, kind
 * (32-bit words; crash.c).
 */
    /* 1 KB of stack, in SDRAM that nothing else uses (.persist, never loaded or zeroed). */
    .section .persist.5stack, "aw", @nobits
    .balign 8
    .space 1024
_jim_crash_stack_top:

    /* E156: the data CPLB miss handler's save area (L1 bank A's .bss: never itself a miss). E220: global, isolate_entry.S
     * reads a returning module's R0 from it. */
    .section .bss
    .balign 4
    .global _jim_exc_save
_jim_exc_save:
    .space 24

#define JIM_OP1_PAGES_ASM 6 /* op1_isolate.h's JIM_OP1_PAGES (isolate.c asserts they agree) */

    .section .text, "ax"
    .global _jim_crash_entry_exception
    .type _jim_crash_entry_exception, STT_FUNC
_jim_crash_entry_exception:
    /* E156: a data CPLB miss (EXCAUSE 0x26, PRM p4-43) in SDRAM loads the 4 MB page's descriptor (cache.c's flags;
     * .persist's page uncached) into the next entry of the rotation in turn, and returns to the access. Anything else
     * goes on to the crash report as before, every register as it was. No stack: P0 waits in RETE, the rest in L1.
     * E220: RETE, not USP (as until E220): in user mode USP is the module's stack pointer, which a serviced miss must
     * give back unchanged; RETE is written only by an emulation event (PRM rev 2.2 p4-49), and no
     * emulator is attached; supervisor code may move to and from it (p9-6). An exception taken in user mode (an
     * isolated module's call, ADR 0019) goes to isolate_entry.S instead of the crash report: the module, not the OS. */
    RETE = P0;
    P0.H = _jim_exc_save;
    P0.L = _jim_exc_save;
    [P0 + 0] = R0;
    [P0 + 4] = R1;
    R0 = ASTAT;
    [P0 + 8] = R0;
    R0 = SEQSTAT;
    R1 = 0x3F;
    R0 = R0 & R1;
    R1 = 0x26;
    CC = R0 == R1;
    IF !CC JUMP .Lnot_miss;
    [P0 + 12] = R2;
    [P0 + 16] = R3;
    [P0 + 20] = P1;
    P1.H = 0xFFE0;          /* DCPLB_FAULT_ADDR */
    P1.L = 0x000C;
    R0 = [P1];
    R1.H = 0x0400;          /* SDRAM's end, 64 MB */
    R1.L = 0x0000;
    CC = R0 < R1 (IU);
    IF !CC JUMP .Lmiss_other;
    R1.H = 0xFFC0;          /* the 4 MB page */
    R1.L = 0x0000;
    R0 = R0 & R1;
    P1.H = _jim_op1_dcplb_arena; /* E220: the module arena's page is never one of the rotation's */
    P1.L = _jim_op1_dcplb_arena;
    R2 = [P1];
    CC = R0 == R2;
    IF CC JUMP .Lmiss_arena;
    P1.H = _jim_op1_dcplb_arena2; /* E235: and its second page */
    P1.L = _jim_op1_dcplb_arena2;
    R2 = [P1];
    CC = R0 == R2;
    IF CC JUMP .Lmiss_arena;
    P1.H = _jim_op1_dcplb_victim;
    P1.L = _jim_op1_dcplb_victim;
    R1 = [P1];              /* this entry, 2 to the rotation's end (E171: 1 is the write-back page, locked) */
    R3 = R1;
    R3 += 1;
    P1.H = _jim_op1_dcplb_end;
    P1.L = _jim_op1_dcplb_end;
    R2 = [P1];
    CC = R3 < R2 (IU);
    IF CC JUMP .Lmiss_next;
    R3 = 2;
.Lmiss_next:
    P1.H = _jim_op1_dcplb_victim;
    P1.L = _jim_op1_dcplb_victim;
    [P1] = R3;
    P1.H = _jim_op1_dcplb_cached;
    P1.L = _jim_op1_dcplb_cached;
    R2 = [P1];
    R3.H = 0x0240;          /* .persist's page: uncached */
    R3.L = 0x0000;
    CC = R0 == R3;
    IF !CC JUMP .Lmiss_lent;
    P1.H = _jim_op1_dcplb_uncached;
    P1.L = _jim_op1_dcplb_uncached;
    R2 = [P1];
    JUMP .Lmiss_write;
.Lmiss_lent:                /* E286: a page lent to the domain whose call is being made (isolate.c's jim_op1_lent: */
    P1.H = _jim_op1_lent;   /* lo, hi; 0, 0 when none) is user-writable while it is: CPLB_USER_WR, bit 3 (PRM rev 2.2 */
    P1.L = _jim_op1_lent;   /* p6-63). Every other page of the rotation stays read-only in user mode. */
    R3 = [P1];
    CC = R0 < R3 (IU);
    IF CC JUMP .Lmiss_write;
    R3 = [P1 + 4];
    CC = R0 < R3 (IU);
    IF !CC JUMP .Lmiss_write;
    BITSET (R2, 3);
.Lmiss_write:               /* R1 the entry, R0 its address, R2 its flags */
    R1 <<= 2;
    R3.H = 0xFFE0;          /* DCPLB_DATAn: invalid while its address changes */
    R3.L = 0x0200;
    R3 = R3 + R1;
    P1 = R3;
    R3 = 0;
    [P1] = R3;
    R3.H = 0xFFE0;          /* DCPLB_ADDRn */
    R3.L = 0x0100;
    R3 = R3 + R1;
    P1 = R3;
    [P1] = R0;
    R3.H = 0xFFE0;          /* DCPLB_DATAn */
    R3.L = 0x0200;
    R3 = R3 + R1;
    P1 = R3;
    [P1] = R2;
    SSYNC;
    CSYNC;
    P1.H = _jim_op1_dcplb_misses;
    P1.L = _jim_op1_dcplb_misses;
    R3 = [P1];
    R3 += 1;
    [P1] = R3;
    R1 = 15;                /* E236: the last 16 pages mapped, for finding a thrash (cache.c) */
    R3 = R3 & R1;
    R3 <<= 2;
    P1.H = _jim_op1_dcplb_recent;
    P1.L = _jim_op1_dcplb_recent;
    R1 = P1;
    R3 = R3 + R1;
    P1 = R3;
    R1 = RETX;
    [P1] = R1;
    P1 = [P0 + 20];
    R3 = [P0 + 16];
    R2 = [P0 + 12];
    R0 = [P0 + 8];
    ASTAT = R0;
    R1 = [P0 + 4];
    R0 = [P0 + 0];
    P0 = RETE;
    RTX;
.Lmiss_arena:               /* E220: in the arena, outside the windows of the call being made */
    P1.H = 0xFFE0;          /* IPEND */
    P1.L = 0x2108;
    R1 = [P1];
    R2 = 0x18;              /* the exception's own bit and the global disable */
    R2 = ~R2;
    R1 = R1 & R2;
    CC = R1 == 0;
    IF CC JUMP .Lmiss_page;
    P1.H = 0xFFE0;          /* the core's own access (the loader, a copy): its 1 KB page, supervisor writes only, */
    P1.L = 0x000C;          /* in entry 10. A 1 KB page lies wholly inside or outside a window (windows are whole */
    R0 = [P1];              /* pages of 1 KB or more): outside, as it missed, so it never overlaps one. */
    R1 = 0x3FF;
    R1 = ~R1;
    R0 = R0 & R1;
    R1 = 10;
    P1.H = _jim_op1_dcplb_arena_flags;
    P1.L = _jim_op1_dcplb_arena_flags;
    R2 = [P1];
    P1.H = _jim_op1_dcplb_misses_core; /* E376: counted apart (R3 is .Lmiss_write's to use) */
    P1.L = _jim_op1_dcplb_misses_core;
    R3 = [P1];
    R3 += 1;
    [P1] = R3;
    JUMP .Lmiss_write;
.Lmiss_page:                /* E252: a module's access in the arena, outside the four windows it has now (E379): one of */
    P1.H = 0xFFE0;          /* its own pages (isolate.c's jim_op1_domain: addr[4] 0, data[4] 16, next 32, then its pages, */
    P1.L = 0x000C;          /* 16 bytes each: start, end, mask, data) goes into entries 12-15 in turn; anything else */
    R0 = [P1];              /* is its fault. The domain is in the core's write-back page (entry 1, locked): no miss. */
    P1.H = _jim_op1_domain_now;
    P1.L = _jim_op1_domain_now;
    P1 = [P1];
    CC = P1 == 0;
    IF CC JUMP .Lmiss_user;
    R3 = JIM_OP1_PAGES_ASM;
    P1 += 36;
.Lpage:
    R1 = [P1];
    CC = R0 < R1 (IU);
    IF CC JUMP .Lpage_next;
    R1 = [P1 + 4];
    CC = R0 < R1 (IU);
    IF CC JUMP .Lpage_found;
.Lpage_next:
    P1 += 16;
    R3 += -1;
    CC = R3 == 0;
    IF !CC JUMP .Lpage;
    JUMP .Lmiss_user;       /* outside its own memory */
.Lpage_found:
    R1 = [P1 + 8];
    R0 = R0 & R1;           /* the page's address */
    R2 = [P1 + 12];         /* and its descriptor */
    P1.H = _jim_op1_domain_now;
    P1.L = _jim_op1_domain_now;
    P1 = [P1];
    R1 = [P1 + 32];         /* which window: 0 to 3 */
    R3 = R1;
    R3 += 1;
    BITCLR (R3, 2);
    [P1 + 32] = R3;
    R1 <<= 2;
    R3 = P1;
    R3 = R3 + R1;
    P1 = R3;
    [P1] = R0;              /* the domain's windows as they now are: isolate.c puts them in at its next call */
    [P1 + 16] = R2;
    R1 >>= 2;
    R1 += 12;
    P1.H = _jim_op1_dcplb_misses_module; /* E376: counted apart */
    P1.L = _jim_op1_dcplb_misses_module;
    R3 = [P1];
    R3 += 1;
    [P1] = R3;
    P1.H = 0xFFE0;          /* entry 10 (the core's 1 KB view) may lie in this page: out, so no two entries overlap */
    P1.L = 0x0228;
    R3 = 0;
    [P1] = R3;
    JUMP .Lmiss_write;
.Lmiss_other:               /* outside SDRAM: a real fault, the module's in user mode */
    P1.H = 0xFFE0;
    P1.L = 0x2108;
    R1 = [P1];
    R2 = 0x18;
    R2 = ~R2;
    R1 = R1 & R2;
    CC = R1 == 0;
    IF CC JUMP .Lmiss_user;
    P1 = [P0 + 20];
    R3 = [P0 + 16];
    R2 = [P0 + 12];
    JUMP .Lcrash;
.Lmiss_user:
    R0 = 0x26;
.Lto_isolate:
    JUMP.L _jim_op1_isolate_exc;
.Lnot_miss:                 /* R0: EXCAUSE. Taken in user mode: an isolated module's (IPEND but this and bit 4 0) */
    P0.H = 0xFFE0;
    P0.L = 0x2108;
    R1 = [P0];
    P0.H = _jim_exc_save;
    P0.L = _jim_exc_save;
    [P0 + 12] = R2;
    R2 = 0x18;
    R2 = ~R2;
    R1 = R1 & R2;
    R2 = [P0 + 12];
    CC = R1 == 0;
    IF CC JUMP .Lto_isolate;
    .global _jim_crash_exc_crash
_jim_crash_exc_crash:       /* P0 the save area */
.Lcrash:
    R0 = [P0 + 8];
    ASTAT = R0;
    R1 = [P0 + 4];
    R0 = [P0 + 0];
    P0 = RETE;
    USP = P0;
    P0.H = _jim_crash_regs;
    P0.L = _jim_crash_regs;
    [P0 + 0] = R0;
    R0 = 1;                 /* JIM_CRASH_EXCEPTION */
    JUMP .Lsave;
    .size _jim_crash_entry_exception, . - _jim_crash_entry_exception

    .global _jim_crash_entry_hwerror
    .type _jim_crash_entry_hwerror, STT_FUNC
_jim_crash_entry_hwerror:
    USP = P0;
    P0.H = _jim_crash_regs;
    P0.L = _jim_crash_regs;
    [P0 + 0] = R0;
    R0 = 2;                 /* JIM_CRASH_HWERROR */
.Lsave:
    [P0 + 88] = R0;
    [P0 + 4] = R1;
    [P0 + 8] = R2;
    [P0 + 12] = R3;
    [P0 + 16] = R4;
    [P0 + 20] = R5;
    [P0 + 24] = R6;
    [P0 + 28] = R7;
    R0 = USP;
    [P0 + 32] = R0;
    [P0 + 36] = P1;
    [P0 + 40] = P2;
    [P0 + 44] = P3;
    [P0 + 48] = P4;
    [P0 + 52] = P5;
    [P0 + 56] = SP;
    [P0 + 60] = FP;
    R0 = ASTAT;
    [P0 + 64] = R0;
    R0 = RETS;
    [P0 + 68] = R0;
    R0 = RETX;
    [P0 + 72] = R0;
    R0 = RETI;
    [P0 + 76] = R0;
    R0 = RETN;
    [P0 + 80] = R0;
    R0 = SEQSTAT;
    [P0 + 84] = R0;
    SP.H = _jim_crash_stack_top;
    SP.L = _jim_crash_stack_top;
    FP = SP;
    SP += -12;
    CALL _jim_crash_handle;
.Lstop:
    IDLE;                   /* not reached: jim_crash_handle restarts */
    JUMP .Lstop;
    .size _jim_crash_entry_hwerror, . - _jim_crash_entry_hwerror
