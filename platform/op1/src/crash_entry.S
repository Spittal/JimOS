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

    .section .text, "ax"
    .global _jim_crash_entry_exception
    .type _jim_crash_entry_exception, STT_FUNC
_jim_crash_entry_exception:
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
