/*
 * The crash report (M3.2, E69). When JimOS fails, what it was doing is kept in a record in .persist (op1.ld), which
 * outlives a restart, and the unit restarts. The next boot, the installed image or another, finds the record,
 * logs it and shows it on screen; `jimos crash` reads it over USB (vendor request 8) and resolves its addresses
 * against the ELF.
 *
 * What is caught:
 * - an exception (EVT3) or a hardware error (EVT5): the registers when it happened, then a restart;
 * - a hang: the watchdog (8 s, reset mode: the RAM run loader's own, E45, and armed by the installed image too)
 *   resets the unit. It can't say where it was, so the audio interrupt notes the main loop's PC each time it
 *   preempts it, in `alive`; a boot that finds `alive` still marked running (no clean restart or hand-over
 *   since) reports that PC. A quick power cycle can look the same: SDRAM keeps its contents for a moment.
 * - the audio stopping for 2 s while the codec clocks.
 *
 * Restarting always goes through TE-BOOT, so COM held still opens its menu even if an image crashes at every
 * start (SAFETY.md goal B).
 */
#ifndef JIM_OP1_CRASH_H
#define JIM_OP1_CRASH_H

#include <stdint.h>

#define JIM_CRASH_MAGIC 0x4A435231u /* "JCR1" */
#define JIM_ALIVE_MAGIC 0x4A414C56u /* "JALV" */

enum {
    JIM_CRASH_NONE = 0,
    JIM_CRASH_EXCEPTION = 1, /* EVT3: SEQSTAT's EXCAUSE says which; RETX the instruction */
    JIM_CRASH_HWERROR = 2,   /* EVT5: SEQSTAT's HWERRCAUSE; RETI where the core was when it was raised (later) */
    JIM_CRASH_HANG = 3,      /* the last run ended with no clean restart: the watchdog, or the power */
    JIM_CRASH_AUDIO = 4,     /* the audio interrupt stopped for 2 s */
};

/* 256 bytes, every field a 32-bit word; tools/jimos.py decodes the same layout. */
typedef struct jim_crash_record {
    uint32_t magic;
    uint32_t kind;
    uint32_t r[8];
    uint32_t p[6];
    uint32_t sp, fp, astat, rets, retx, reti, retn, seqstat;
    uint32_t pc;        /* where it happened, by kind: RETX, RETI, the main loop's last PC, or the caller */
    uint32_t uptime_ms; /* since the crashed image started */
    uint32_t identity;  /* an address in the crashed image (jim_crash_handle's): which build it was */
    uint32_t shown;     /* a boot has logged and shown it */
    uint32_t count;     /* crashes in a row, each within 10 s of its start */
    uint32_t dcplb_fault, icplb_fault;
    uint32_t stack[32]; /* from sp, if sp pointed into memory */
    uint32_t check;     /* ~sum of the words before it */
} jim_crash_record;

/* Notes how the last run ended (`alive`), marks this one running, and installs the exception and hardware-error
 * vectors. Early in main. */
void jim_crash_init(void);
/* The record of a crash not shown yet, copied to `out`, and marked shown: 1; else 0. A hang is found here too
 * (`alive` was still running at this boot), and becomes a record. Call after jim_crash_init's caller has a log. */
int jim_crash_take(jim_crash_record *out);
/* Up to `max` lines (47 characters each, at most) describing `rec`, for the screen and the log. Returns the count. */
int jim_crash_describe(const jim_crash_record *rec, char lines[][48], int max);

/* SWRST as read at start (E69): bit 14 a watchdog reset, 13 a double fault, 15 a software reset. */
uint16_t jim_crash_swrst(void);
/* The main loop's time, for `alive` and the record (ms since start). */
void jim_crash_tick(uint32_t now_ms);
/* From the audio interrupt: the PC it preempted (the main loop's, or another interrupt's). */
void jim_crash_note_pc(uint32_t pc);
/* A clean restart or hand-over to another image is coming: not a hang. */
void jim_crash_clean(void);
/* E155: the power switch went off now (on battery the power goes within moments); and at start, the ms into the last
 * run at which it did, if that run stopped there (not a hang: no crash reported), else 0. */
void jim_crash_power_off(uint32_t now_ms);
uint32_t jim_crash_switched_off(void);
/* A crash found by software (JIM_CRASH_AUDIO): records it and restarts. */
void jim_crash_now(uint32_t kind) __attribute__((noreturn));

/* Vendor request 8: the record, `value` its byte offset, at most `max` bytes (64). -1 if out of range. */
#define JIM_CRASH_REQUEST 8u
int jim_crash_reply(uint16_t value, uint8_t *out, unsigned max);

#endif
