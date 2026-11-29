/*
 * Startup for JimOS images on the OP-1 (emulator only for now).
 *
 * Stack in the scratchpad, .bss zeroed (L1 only; .sdram is not cleared:
 * whoever owns a buffer there fills it), CYCLES started, then main. If main
 * returns, the core idles in a loop. No interrupts are enabled here.
 */
    .section .text.start, "ax"
    .global start
    .type start, STT_FUNC
start:
    SP.H = __stack_top;
    SP.L = __stack_top;
    FP = SP;

    P0.H = __bss_start;
    P0.L = __bss_start;
    P1.H = __bss_end;
    P1.L = __bss_end;
    R0 = 0;
.Lzero:
    CC = P0 < P1 (IU);
    IF !CC JUMP .Lzeroed;
    [P0++] = R0;
    JUMP .Lzero;
.Lzeroed:

    R0 = SYSCFG;
    BITSET(R0, 1);          /* CCEN: start the cycle counter */
    SYSCFG = R0;
    CSYNC;

    SP += -12;              /* outgoing argument area the C ABI expects */
    CALL _main;
.Lhalt:
    IDLE;
    JUMP .Lhalt;
    .size start, . - start
