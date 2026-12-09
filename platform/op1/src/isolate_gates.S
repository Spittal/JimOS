/*
 * The gates' stubs (ADR 0019, E221; core/os/isolated.def): what an isolated module calls instead of a drawing export.
 * Each puts its gate's number in R3 (a scratch register across a call, the C ABI) and raises EXCPT 14: the exception
 * (isolate_entry.S, _jim_op1_isolate_exc) ends the user-mode call with the module's registers saved, the core checks
 * the arguments and makes the call in supervisor mode (core/os/src/gates.c), then resumes the module here, at the RTS,
 * with the result in R0 (EXCPT is a service exception: RETX is the next instruction, PRM rev 2.2 p4-49).
 *
 * The numbers are isolated.def's order of JIM_GATE lines: the macro's \@ counts its expansions from 0, the order
 * gates.c's table is built in. In L1 code, which is readable in user mode (cache.c's ICPLB 0, E220).
 * System code (assembly-rules.md: exempt like crash_entry.S): it must raise EXCPT.
 */
    .section .text, "ax"

    .macro GATE name
    .global _jim_gate_\name
    .type _jim_gate_\name, STT_FUNC
_jim_gate_\name:
    R3 = \@ (Z);
    EXCPT 14;
    RTS;
    .size _jim_gate_\name, . - _jim_gate_\name
    .endm

#define JIM_GATE(name, sig) GATE name
#define JIM_SUBST(name)
#define JIM_DENY(name)
#include "../../../core/os/isolated.def"
