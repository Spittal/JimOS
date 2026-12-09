/*
 * Isolated calls (ADR 0019, SAFETY.md S10, E220): a loaded module's callback run in user mode, where no MMR and no
 * protected instruction can be reached (PRM rev 2.2 pp. 3-3, 3-4: "Any attempt to access MMR space in User mode causes
 * an exception"), and where the data CPLBs let it write only its own windows (isolate.c, cache.c).
 *
 * The processor is in user mode only while no event is in service: IPEND, bit 4 aside, all zero (p3-2, Table 3-1).
 * The main loop runs as IVG15's handler (crt0.S) and the audio as IVG11's, so a call from either first leaves every
 * level in service: one RTI each, RTI clearing the highest-priority bit of IPEND (p4-50). Interrupts that couldn't
 * preempt the caller stay masked meanwhile (IMASK), the core timer (IVTMR, HRM rev 1.2 ch. 11) excepted: it is the
 * call's budget.
 *
 * The way back is an event: the module's return lands on _jim_op1_user_return's EXCPT 15; a fault is its exception
 * (crash_entry.S sends any exception taken in user mode here); an overrun is the timer's interrupt. Each records why in
 * the call's frame, then RAISEs IVG15 (and from there IVG14) to rebuild the levels the call left: the main loop's at
 * IVG15, a handler's at IVG14, which IMASK and IPEND[4] make behave as the handler's own level did (nothing nests over
 * it). The raised level is taken before any user code runs again (p4-82, "Deferring Exception Processing").
 *
 * The frame (isolate.c, jim_op1_ucall_frame), word offsets:
 *   0 fn, 4-24 args 0-5, 28 the user's SP, 32 budget (cycles), 36 status (0 running, 1 returned, 2 fault,
 *   3 overrun, 4 refused), 40 the module's return value, 44 EXCAUSE, 48 PC, 52 DCPLB_FAULT_ADDR, 56 elapsed cycles,
 *   60 IPEND at the call (bit 4 clear), 64 IMASK at the call, 68 RETI at the call, 72 the kernel SP, 76 the outer
 *   call's frame, 80 CYCLES at the call, 84 the outer call's timer count left (0: none), 88 DCPLB_STATUS, 92 the
 *   call's flags (isolate.c's), 160 USP at the call (E222: the preempted call's, given back). (E234: the gates are
 *   gone; an EXCPT 14 is a fault as any other.)
 *
 * System code (assembly-rules.md: exempt like crt0.S and crash_entry.S): it must use RTI, RTX, RAISE, CLI, STI and
 * write CYCLES. The trampoline's own stack: 40 bytes (tools/stack_calls.json).
 */
/* crash_entry.S's, in the images that have it (every jimos-os image); the others never enter user mode. */
    .weak _jim_exc_save
    .weak _jim_crash_exc_crash

/* E253: where a call's cycles go. With JIM_ISOLATE_STAMPS defined, CYCLES is written into the frame's spare words at
 * each stage (96 the entry, 100 before the RTI into the module, 104 its exception back, 108 the way back raised,
 * 112 IVG15, 116 IVG14, 120 before the RTS); isolate_test.c prints them. Off in what ships: two instructions a stamp. */
#ifdef JIM_ISOLATE_STAMPS
#define STAMP(reg, off) reg = CYCLES; [P5 + off] = reg;
#else
#define STAMP(reg, off)
#endif

#define IPEND_H 0xFFE0
#define IPEND_L 0x2108
#define IMASK_L 0x2104
#define ILAT_L 0x210C
#define TCNTL_L 0x3000

    .section .bss
    .balign 4
    .global _jim_op1_ucall_top
_jim_op1_ucall_top:         /* the innermost call's frame, 0 when none */
    .space 4

    .section .text, "ax"

/* int jim_op1_ucall(jim_op1_ucall_frame *f): the call made; returns the frame's status. */
    .global _jim_op1_ucall
    .type _jim_op1_ucall, STT_FUNC
_jim_op1_ucall:
    [--SP] = (R7:4, P5:3);
    [--SP] = FP;
    [--SP] = RETS;
    P5 = R0;
    STAMP(R0, 96)
    CLI R3;
    /* Which levels are in service: IVG15 (the main loop), one handler's (IVG6-14: handlers don't nest, audio-stack.md),
     * or both. Anything else (an exception's, an NMI's, two handlers') is refused. */
    P4.H = IPEND_H;
    P4.L = IPEND_L;
    R2 = [P4];
    BITCLR (R2, 4);
    R0 = 0x7FFF (Z);
    R1 = R2 & R0;
    R0 = 0x3F (Z);
    R0 = R1 & R0;
    CC = R0 == 0;
    IF !CC JUMP .Lrefuse;
    R0 = R1;
    R0 += -1;
    R0 = R1 & R0;
    CC = R0 == 0;
    IF !CC JUMP .Lrefuse;
    CC = R2 == 0;
    IF CC JUMP .Lrefuse;
    R0 = [P4 + 4];          /* ILAT. E251: a hardware error latched already (a handler's own: IVHW waits for its RTI) */
    CC = BITTST (R0, 5);    /* is the caller's, never this module's: no call, and the crash report takes it */
    IF CC JUMP .Lrefuse;
    [P5 + 60] = R2;
    [P5 + 64] = R3;
    R0 = RETI;
    [P5 + 68] = R0;
    [P5 + 72] = SP;
    R0 = USP;               /* E222: the user SP of a call this one preempted (USP is one register): back at the end */
    [P5 + 160] = R0;
    P4.H = _jim_op1_ucall_top;
    P4.L = _jim_op1_ucall_top;
    R1 = [P4];              /* the call this one is made over (the main loop's, from the audio path), or 0 */
    [P5 + 76] = R1;
    [P4] = P5;
    R0 = 0;
    [P5 + 36] = R0;
    [P5 + 84] = R0;
    R0 = CYCLES;
    [P5 + 80] = R0;
    /* The timer: this call's budget armed. E253: with no call open it is stopped and no tick is latched (every call's
     * end stops it and cancels the latch, .Lrewind; only an outer call's countdown is started again, .Lfinish), so the
     * count is written and it is started: two MMR writes. Over an open call: its count kept, the timer stopped (TCOUNT
     * is written only while stopped, HRM p11-6), a tick latched for it cancelled (ILAT written with IMASK[6] 0: CLI;
     * PRM p4-41). */
    P4.H = IPEND_H;
    P4.L = TCNTL_L;
    CC = R1 == 0;
    IF CC JUMP .Lu_arm (BP);
    R1 = [P4];
    R0 = 0;
    CC = BITTST (R1, 1);
    IF !CC JUMP .Lu_outer;
    R0 = [P4 + 12];
    CC = R0 == 0;
    IF !CC JUMP .Lu_outer;
    R0 = 1;
.Lu_outer:
    [P5 + 84] = R0;
    R0 = 1;
    [P4] = R0;
    P3.H = IPEND_H;
    P3.L = ILAT_L;
    R0 = 0x40;
    [P3] = R0;
.Lu_arm:
    R0 = [P5 + 32];
    [P4 + 12] = R0;
    R0 = 3;
    [P4] = R0;
    /* The mask in user mode: a handler's call, the timer and the way back only; the main loop's, its own too. E251:
     * and the hardware error (IVHW) if the caller had it (crash.c unmasks it at start): a module's bus error is taken
     * while it runs, at _jim_op1_hwerr, not left latched for the caller. */
    R7 = 0xC040 (Z);
    R0 = 0x20;
    R0 = R3 & R0;
    R7 = R7 | R0;
    R0 = 0x8000 (Z);
    CC = R2 == R0;
    IF !CC JUMP .Lu_mask;
    R7 = R7 | R3;
.Lu_mask:
    /* The user's stack, arguments 4-6 above the 12 bytes a callee may use (the C ABI). */
    P3 = [P5 + 28];
    R0 = [P5 + 16];
    [P3 + 12] = R0;
    R0 = [P5 + 20];
    [P3 + 16] = R0;
    R0 = [P5 + 24];
    [P3 + 20] = R0;
    USP = P3;
    P0.H = _jim_op1_user_return;
    P0.L = _jim_op1_user_return;
    RETS = P0;
.Lu_levels:
    /* A handler's call over the main loop: its level left first (IMASK 0: nothing is taken between). */
    CC = BITTST (R2, 15);
    IF !CC JUMP .Lu_last;
    R0 = 0x8000 (Z);
    CC = R2 == R0;
    IF CC JUMP .Lu_last;
    P0.H = .Lu_last;
    P0.L = .Lu_last;
    RETI = P0;
    RTI;
.Lu_last:
    STI R7;
    P0 = [P5 + 0];
    [--SP] = P0;
    RETI = [SP++];          /* interrupts held from here until the RTI (p4-63) */
    /* E253: L0-L3 and the loop counters aren't cleared here (they were until E253): the caller is compiled C, which
     * has them zero at every call (the ABI: circular addressing off, no hardware loop around a call); they are
     * cleared on the way back, where the module may have left anything. */
    STAMP(R0, 100)
    R0 = [P5 + 4];
    R1 = [P5 + 8];
    R2 = [P5 + 12];
    RTI;                    /* into the module, in user mode */
.Lrefuse:
    STI R3;
    R0 = 4;
    [P5 + 36] = R0;
    RETS = [SP++];
    FP = [SP++];
    (R7:4, P5:3) = [SP++];
    RTS;
    .size _jim_op1_ucall, . - _jim_op1_ucall

/* Where a module's callback returns to (RETS), in user mode. JUMP after EXCPT: anomaly 05000494's workaround (an
 * EXCPT lost to a simultaneous NMI is issued again). */
    .global _jim_op1_user_return
    .type _jim_op1_user_return, STT_FUNC
_jim_op1_user_return:
    EXCPT 15;
    JUMP _jim_op1_user_return;
    .size _jim_op1_user_return, . - _jim_op1_user_return

/* Where an RTX or RTI leaving the event for the raised level points: never run (the raised level is taken first), and
 * harmless in user mode if it were. */
.Lnever:
    JUMP .Lnever;

/* From crash_entry.S: an exception taken in user mode. R0 EXCAUSE; the module's R0 in _jim_exc_save. */
    .global _jim_op1_isolate_exc
    .type _jim_op1_isolate_exc, STT_FUNC
_jim_op1_isolate_exc:
.Lx_find:
    P5.H = _jim_op1_ucall_top;
    P5.L = _jim_op1_ucall_top;
    P5 = [P5];
    CC = P5 == 0;
    IF CC JUMP .Lorphan;
.Lx_have:
    STAMP(R1, 104)
    [P5 + 44] = R0;
    R1 = RETX;              /* where: a fault's place; a return's too (E251: a bus error found at the call's end) */
    [P5 + 48] = R1;
    R1 = 15;
    CC = R0 == R1;
    IF !CC JUMP .Lx_fault;
    P4.H = _jim_exc_save;
    P4.L = _jim_exc_save;
    R2 = [P4];
    [P5 + 40] = R2;
    R1 = 1;                 /* returned */
.Lx_status:
    [P5 + 36] = R1;
    CALL .Lrewind;
    P0.H = .Lnever;
    P0.L = .Lnever;
    RETX = P0;
    RTX;
.Lx_fault:                  /* what it touched (E253: read for a fault only, not at every return) */
    P4.H = 0xFFE0;
    P4.L = 0x0008;          /* DCPLB_STATUS, then DCPLB_FAULT_ADDR (PRM pp. 6-67, 6-69) */
    R1 = [P4];
    [P5 + 88] = R1;
    R1 = [P4 + 4];
    [P5 + 52] = R1;
    R1 = 2;                 /* a fault */
    JUMP .Lx_status;
.Lorphan:                   /* user mode with no call: can't happen; the crash report then */
    P0.H = _jim_exc_save;
    P0.L = _jim_exc_save;
    JUMP.L _jim_crash_exc_crash;
    .size _jim_op1_isolate_exc, . - _jim_op1_isolate_exc

/* The core timer's interrupt (EVT6): the call's budget spent. In user mode, the module is stopped; in supervisor code
 * (the call's own way in or out), it is given 5 us more once back in user mode. */
    .global _jim_op1_tick
    .type _jim_op1_tick, STT_FUNC
_jim_op1_tick:
    [--SP] = ASTAT;
    [--SP] = R0;
    [--SP] = R1;
    [--SP] = P0;
    P0.H = IPEND_H;
    P0.L = IPEND_L;
    R0 = [P0];
    R1 = 0x50 (Z);
    R1 = ~R1;
    R0 = R0 & R1;
    CC = R0 == 0;
    IF CC JUMP .Lt_user;
.Lt_again:
    P0.H = IPEND_H;
    P0.L = TCNTL_L;
    R0 = 1;
    [P0] = R0;
    R0 = 2000 (Z);
    [P0 + 12] = R0;
    R0 = 3;
    [P0] = R0;
    P0 = [SP++];
    R1 = [SP++];
    R0 = [SP++];
    ASTAT = [SP++];
    RTI;
.Lt_user:
    P5.H = _jim_op1_ucall_top;
    P5.L = _jim_op1_ucall_top;
    P5 = [P5];
    CC = P5 == 0;
    IF CC JUMP .Lt_again;
    R0 = 3;                 /* an overrun */
    [P5 + 36] = R0;
    R0 = RETI;
    [P5 + 48] = R0;
    R0 = 0;
    [P5 + 44] = R0;
    CALL .Lrewind;
    P0.H = .Lnever;
    P0.L = .Lnever;
    RETI = P0;
    RTI;
    .size _jim_op1_tick, . - _jim_op1_tick

/* E251: the hardware error interrupt (EVT5 once isolation is on; PRM rev 2.2 pp. 4-71 to 4-73). Taken in user mode
 * (IPEND but this level and bit 4 clear) with a call open and HWERRCAUSE 0x03 (an access to memory that isn't there),
 * it is the module's: the call ends as a fault, cause 0x200 + HWERRCAUSE, `pc` RETI (near it: the error is imprecise,
 * p4-72). If the call had ended already (its return's EXCPT taken first, the error after), the fault replaces it.
 * Anything else is the core's: the crash report, every register as it was.
 * What can't be told apart: an error a handler or a DMA caused while the module's call was open (both the core's bugs)
 * is taken here once the handler has returned to the module, and counts as the module's. */
    .weak _jim_crash_entry_hwerror
    .global _jim_op1_hwerr
    .type _jim_op1_hwerr, STT_FUNC
_jim_op1_hwerr:
    [--SP] = ASTAT;
    [--SP] = R0;
    [--SP] = R1;
    [--SP] = P0;
    P0.H = IPEND_H;
    P0.L = IPEND_L;
    R0 = [P0];
    R1 = 0x30 (Z);
    R1 = ~R1;
    R0 = R0 & R1;
    CC = R0 == 0;
    IF !CC JUMP .Lh_core;
    R0 = SEQSTAT;
    R0 >>= 14;
    R1 = 0x1F;
    R0 = R0 & R1;
    R1 = 3;
    CC = R0 == R1;
    IF !CC JUMP .Lh_core;
    P0.H = _jim_op1_ucall_top;
    P0.L = _jim_op1_ucall_top;
    P0 = [P0];
    CC = P0 == 0;
    IF CC JUMP .Lh_core;
    P5 = P0;                /* the module's registers are of no more use: it is never entered again */
    BITSET (R0, 9);
    [P5 + 44] = R0;
    R0 = RETI;
    [P5 + 48] = R0;
    R0 = 0;
    [P5 + 52] = R0;
    R1 = [P5 + 36];
    R0 = 2;                 /* a fault */
    [P5 + 36] = R0;
    CC = R1 == 0;
    IF !CC JUMP .Lh_ended;
    CALL .Lrewind;
    P0.H = .Lnever;
    P0.L = .Lnever;
    RETI = P0;
.Lh_ended:                  /* the way back is raised already: taken after this RTI */
    RTI;
.Lh_core:
    P0 = [SP++];
    R1 = [SP++];
    R0 = [SP++];
    ASTAT = [SP++];
    JUMP.L _jim_crash_entry_hwerror;
    .size _jim_op1_hwerr, . - _jim_op1_hwerr

/* The call's end, at an event's level (P5 the frame): the timer stopped and read, CYCLES given back if the module
 * wrote it (PRM p21-29: it may, in user mode; S8's waits count on it), and the way back raised. */
.Lrewind:
    P4.H = IPEND_H;
    P4.L = TCNTL_L;
    R1 = 1;
    [P4] = R1;
    R1 = [P4 + 12];
    R2 = [P5 + 32];
    R2 = R2 - R1;
    [P5 + 56] = R2;
    R1 = [P5 + 80];
    R1 = R1 + R2;
    R3 = CYCLES;
    R0 = R3 - R1;
    R2 = 0x1000 (Z);
    CC = R0 < R2 (IU);
    IF CC JUMP .Lr_cycles;
    CYCLES = R1;
.Lr_cycles:
    P4.L = IMASK_L;
    R1 = 0xC000 (Z);
    [P4] = R1;
    R1 = 0x40;
    [P4 + 8] = R1;          /* ILAT: a tick latched meanwhile, cancelled */
    SSYNC;                  /* E251: the module's last accesses done (PRM rev 2.2 p4-72: a hardware error is registered */
    R1 = [P4 + 8];          /* some cycles after its instruction). One latched now and not taken is its own if it is a */
    CC = BITTST (R1, 5);    /* memory access's (HWERRCAUSE 0x03, Table 4-11 p4-73: the only kind user mode can cause; */
    IF !CC JUMP .Lr_raise;  /* 0x02 is a system MMR's and 0x18 RAISE 5, both supervisor's): the call ends as a fault */
    R1 = SEQSTAT;           /* and the latch is cancelled (IMASK[5] is 0 here: p4-41). Any other stays latched: the */
    R1 >>= 14;              /* crash report's, once the caller's mask is back. */
    R2 = 0x1F;
    R1 = R1 & R2;
    R2 = 3;
    CC = R1 == R2;
    IF !CC JUMP .Lr_raise;
    R2 = 0x20;
    [P4 + 8] = R2;
    BITSET (R1, 9);         /* the cause: 0x200 + HWERRCAUSE (op1_isolate.h's JIM_OP1_CAUSE_HWERR) */
    [P5 + 44] = R1;
    R1 = 2;
    [P5 + 36] = R1;
    CSYNC;
.Lr_raise:
    STAMP(R1, 108)
    R1 = [P5 + 60];
    CC = BITTST (R1, 15);
    IF !CC JUMP .Lr_14;
    RAISE 15;
    RTS;
.Lr_14:
    RAISE 14;
    RTS;

/* EVT15 once isolation is on (isolate.c): the main loop's level back. A handler's call goes on to IVG14 over it. */
    .global _jim_op1_resume15
    .type _jim_op1_resume15, STT_FUNC
_jim_op1_resume15:
    P5.H = _jim_op1_ucall_top;
    P5.L = _jim_op1_ucall_top;
    P5 = [P5];
    STAMP(R0, 112)
    R1 = [P5 + 60];
    R0 = 0x7FFF (Z);
    R1 = R1 & R0;
    CC = R1 == 0;
    IF CC JUMP .Lfinish_main;
    [--SP] = RETI;          /* nesting on, as the main loop had it */
    RAISE 14;
.Lr15_wait:
    JUMP .Lr15_wait;        /* IVG14 is taken at once */
.Lfinish_main:
    R0 = [P5 + 68];
    RETI = R0;
    R2 = 1;                 /* the main loop's: nesting on again at the end */
    JUMP .Lfinish;
    .size _jim_op1_resume15, . - _jim_op1_resume15

/* EVT14: a handler's level back (IPEND[4] set, as it had it). */
    .global _jim_op1_resume14
    .type _jim_op1_resume14, STT_FUNC
_jim_op1_resume14:
    P5.H = _jim_op1_ucall_top;
    P5.L = _jim_op1_ucall_top;
    P5 = [P5];
    STAMP(R0, 116)
    R0 = [P5 + 68];
    RETI = R0;              /* the handler's own way back (the main loop's PC, or a module's) */
    R2 = 0;
.Lfinish:
    SP = [P5 + 72];
    R0 = [P5 + 76];
    P4.H = _jim_op1_ucall_top;
    P4.L = _jim_op1_ucall_top;
    [P4] = R0;
    /* The outer call's countdown goes on, less this call's time. */
    R0 = [P5 + 84];
    CC = R0 == 0;
    IF CC JUMP .Lf_timer;
    R1 = [P5 + 56];
    R0 = R0 - R1;
    CC = R0 <= 0;
    IF !CC JUMP .Lf_left;
    R0 = 1;
.Lf_left:
    P4.H = IPEND_H;
    P4.L = TCNTL_L;
    [P4 + 12] = R0;
    R0 = 3;
    [P4] = R0;
.Lf_timer:
    R0 = [P5 + 160];
    USP = R0;               /* E222: a main-loop call the audio path preempted goes on on its own stack */
    R0 = 0;
    L0 = R0;
    L1 = R0;
    L2 = R0;
    L3 = R0;
    LC0 = R0;
    LC1 = R0;
    R0 = [P5 + 64];
    STI R0;                 /* the caller's mask; nothing is taken before the RTS (IPEND[4]) */
    STAMP(R0, 120)
    R0 = [P5 + 36];
    RETS = [SP++];
    FP = [SP++];
    (R7:4, P5:3) = [SP++];
    CC = R2 == 0;
    IF CC JUMP .Lf_rts;
    [--SP] = RETI;          /* the main loop's: nesting on (IPEND[4] cleared, p4-61), its RETI as it was */
    SP += 4;
.Lf_rts:
    RTS;
    .size _jim_op1_resume14, . - _jim_op1_resume14
