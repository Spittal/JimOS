/* The crash report (crash.h, E69). */
#include "crash.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/platform/op1_restart.h"

#define MMR32(address) (*(volatile uint32_t *)(address))
#define EVT3 MMR32(0xFFE0200Cu)
#define EVT5 MMR32(0xFFE02014u)
#define DCPLB_FAULT_ADDR MMR32(0xFFE0000Cu) /* E220: was 0xFFE00008, DCPLB_STATUS (PRM rev 2.2 pp. 6-67, 6-69) */
#define ICPLB_FAULT_ADDR MMR32(0xFFE0100Cu) /* E220: was ICPLB_STATUS */
#define ILAT MMR32(0xFFE0210Cu)
#define SWRST (*(volatile uint16_t *)0xFFC00100u) /* read only here: bits 15-13 the last reset's cause; reading clears them (E69) */
#define IVHW 5u

#define EARLY_MS 10000u /* a crash this soon after start counts towards `count` */

/* In .persist (op1.ld): the same addresses in every image, after the log, so a record outlives the restart and
 * whichever image boots next finds it. Never zeroed: the magic words and the check say whether it holds one. */
static jim_crash_record record __attribute__((section(".persist.4crash"), aligned(32)));
static struct {
    uint32_t magic;
    uint32_t running;   /* 1 from start until a clean restart or hand-over */
    uint32_t main_pc;   /* the last PC the audio interrupt preempted */
    uint32_t uptime_ms;
    uint32_t identity;
    uint32_t off_ms;    /* E155: when the power switch went off (0: it didn't) */
} alive __attribute__((section(".persist.4crash"), aligned(4)));
/* E155: on battery the switch cuts the power: a run that stopped within this of the switch going off ended there. */
#define OFF_GRACE_MS 2000u

/* crash_entry.S's save area (its stack is its own). */
uint32_t jim_crash_regs[23];
void jim_crash_handle(void) __attribute__((noreturn, used));
void jim_crash_entry_exception(void);
void jim_crash_entry_hwerror(void);

static uint32_t now_ms;
static uint16_t swrst; /* at start (E69) */
static int hang_found;
static uint32_t switched_off_ms; /* E155: the last run ended at the power switch, this far in (0: it didn't) */
static jim_crash_record hang; /* the last run's `alive`, as a record */

static uint32_t sum(const jim_crash_record *r)
{
    const uint32_t *w = (const uint32_t *)r;
    uint32_t s = 0;
    for (unsigned i = 0; i < sizeof *r / 4u - 1u; i++) {
        s += w[i];
    }
    return ~s;
}

static int valid(const jim_crash_record *r)
{
    return r->magic == JIM_CRASH_MAGIC && r->check == sum(r);
}

static int in_memory(uint32_t a)
{
    return (a & 3u) == 0 && (a < 0x04000000u - 128u || (a >= 0xFF800000u && a < 0xFF808000u - 128u) ||
                             (a >= 0xFF900000u && a < 0xFF908000u - 128u) || (a >= 0xFFB00000u && a < 0xFFB01000u - 128u));
}

static void finish(uint32_t kind, uint32_t pc) __attribute__((noreturn));
static void finish(uint32_t kind, uint32_t pc)
{
    /* Before the record is overwritten: was the last one an early crash too? */
    const uint32_t before = valid(&record) && record.uptime_ms < EARLY_MS ? record.count : 0u;
    const uint32_t *g = jim_crash_regs;
    for (int i = 0; i < 8; i++) {
        record.r[i] = g[i];
    }
    for (int i = 0; i < 6; i++) {
        record.p[i] = g[8 + i];
    }
    record.sp = g[14];
    record.fp = g[15];
    record.astat = g[16];
    record.rets = g[17];
    record.retx = g[18];
    record.reti = g[19];
    record.retn = g[20];
    record.seqstat = g[21];
    record.kind = kind;
    record.pc = pc;
    record.uptime_ms = now_ms;
    record.identity = (uint32_t)jim_crash_handle;
    record.shown = 0;
    record.count = now_ms < EARLY_MS ? before + 1u : 1u;
    record.dcplb_fault = DCPLB_FAULT_ADDR;
    record.icplb_fault = ICPLB_FAULT_ADDR;
    for (int i = 0; i < 32; i++) {
        record.stack[i] = in_memory(record.sp) ? ((const volatile uint32_t *)record.sp)[i] : 0u;
    }
    record.magic = JIM_CRASH_MAGIC;
    record.check = sum(&record);
    char line[48], n[12];
    jim_str_copy(line, sizeof line, kind == JIM_CRASH_EXCEPTION ? "exception, SEQSTAT " : kind == JIM_CRASH_HWERROR
                                                                                           ? "hardware error, SEQSTAT "
                                                                                           : "audio stopped, SEQSTAT ");
    jim_hex(n, record.seqstat, 8);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, " PC ");
    jim_hex(n, pc, 8);
    jim_str_append(line, sizeof line, n);
    jim_hal_log(JIM_LOG_ERROR, "crash", line);
    jim_hal_log(JIM_LOG_ERROR, "crash", "restarting");
    jim_op1_restart(); /* through TE-BOOT; `alive` stays running, but the record is newer and says what happened */
}

void jim_crash_handle(void)
{
    const uint32_t kind = jim_crash_regs[22];
    finish(kind, kind == JIM_CRASH_EXCEPTION ? jim_crash_regs[18] : jim_crash_regs[19]);
}

void jim_crash_now(uint32_t kind)
{
    __asm__ volatile("CLI R0;" ::: "R0");
    for (int i = 0; i < 23; i++) {
        jim_crash_regs[i] = 0;
    }
    uint32_t sp;
    __asm__ volatile("%0 = SP;" : "=d"(sp));
    jim_crash_regs[14] = sp;
    jim_crash_regs[17] = (uint32_t)__builtin_return_address(0);
    finish(kind, (uint32_t)__builtin_return_address(0));
}

void jim_crash_init(void)
{
    swrst = SWRST;
    /* The last run: still marked running means it never restarted cleanly. If a crash record is newer than it
     * (written by that very run, which then restarted), the record says more; otherwise it hung, or lost power
     * and SDRAM kept `alive` through a quick power cycle. So it takes SWRST's watchdog flag too, which a watchdog
     * reset sets (E69: 0xC000 after watchdog restarts; reading clears it, and nothing before this image reads it). */
    if (alive.magic == JIM_ALIVE_MAGIC && alive.running && (swrst & 0x4000u) &&
        !(valid(&record) && !record.shown && record.identity == alive.identity) && alive.off_ms &&
        alive.uptime_ms - alive.off_ms < OFF_GRACE_MS) {
        /* E155: switched off on battery and quickly on again: the rails sagged without a power-on reset, the core
         * stopped (no tick since the switch), the watchdog restarted it. The power switch, not a hang. */
        switched_off_ms = alive.off_ms;
    } else if (alive.magic == JIM_ALIVE_MAGIC && alive.running && (swrst & 0x4000u) &&
        !(valid(&record) && !record.shown && record.identity == alive.identity)) {
        hang_found = 1;
        for (unsigned i = 0; i < sizeof hang / 4u; i++) {
            ((uint32_t *)&hang)[i] = 0;
        }
        hang.magic = JIM_CRASH_MAGIC;
        hang.kind = JIM_CRASH_HANG;
        hang.pc = alive.main_pc;
        hang.uptime_ms = alive.uptime_ms;
        hang.identity = alive.identity;
        hang.count = 1;
        hang.check = sum(&hang);
    }
    alive.magic = JIM_ALIVE_MAGIC;
    alive.running = 1;
    alive.main_pc = 0;
    alive.uptime_ms = 0;
    alive.off_ms = 0;
    alive.identity = (uint32_t)jim_crash_handle;

    EVT3 = (uint32_t)jim_crash_entry_exception;
    EVT5 = (uint32_t)jim_crash_entry_hwerror;
    uint32_t mask;
    if (!(ILAT & (1u << IVHW))) { /* a hardware error already latched (an earlier image's) would fire at once */
        __asm__ volatile("CLI %0;" : "=d"(mask));
        mask |= 1u << IVHW;
        __asm__ volatile("SSYNC; STI %0;" : : "d"(mask));
    }
}

uint16_t jim_crash_swrst(void)
{
    return swrst;
}

int jim_crash_take(jim_crash_record *out)
{
    if (hang_found) {
        hang_found = 0;
        record = hang; /* `jimos crash` reads it from the record */
    } else if (!valid(&record) || record.shown) {
        return 0;
    }
    record.shown = 1;
    record.check = sum(&record);
    *out = record;
    return 1;
}

static const char *cause(const jim_crash_record *r)
{
    const uint32_t excause = r->seqstat & 0x3Fu, hwcause = (r->seqstat >> 14) & 0x1Fu;
    switch (r->kind) {
    case JIM_CRASH_EXCEPTION:
        switch (excause) {
        case 0x21: return "undefined instruction";
        case 0x22: return "illegal instruction combination";
        case 0x23: return "data access violation";
        case 0x24: return "misaligned data access";
        case 0x25: return "unrecoverable event";
        case 0x26: return "data CPLB miss";
        case 0x27: return "data CPLB multiple hits";
        case 0x28: return "watchpoint";
        case 0x2A: return "misaligned instruction fetch";
        case 0x2B: return "instruction access violation";
        case 0x2C: return "instruction CPLB miss";
        case 0x2D: return "instruction CPLB multiple hits";
        case 0x2E: return "supervisor resource in user mode";
        default: return excause < 0x10u ? "EXCPT instruction" : "exception";
        }
    case JIM_CRASH_HWERROR:
        switch (hwcause) {
        case 0x02: return "system MMR error";
        case 0x03: return "external memory addressing error";
        case 0x12: return "performance monitor overflow";
        case 0x18: return "RAISE 5";
        default: return "hardware error";
        }
    case JIM_CRASH_HANG: return "no clean restart: hung, or power";
    case JIM_CRASH_AUDIO: return "the audio stopped for 2 s";
    default: return "unknown";
    }
}

int jim_crash_describe(const jim_crash_record *r, char lines[][48], int max)
{
    char n[12];
    int count = 0;
    if (count < max) {
        jim_str_copy(lines[count++], 48, cause(r));
    }
    if (count < max) {
        jim_str_copy(lines[count], 48, r->kind == JIM_CRASH_HANG ? "main loop at " : "at ");
        jim_hex(n, r->pc, 8);
        jim_str_append(lines[count], 48, n);
        jim_str_append(lines[count], 48, ", ");
        jim_decimal(n, (int32_t)(r->uptime_ms / 1000u));
        jim_str_append(lines[count], 48, n);
        jim_str_append(lines[count++], 48, " s in");
    }
    if (count < max) {
        jim_str_copy(lines[count++], 48, "jimos crash: the details");
    }
    return count;
}

void jim_crash_tick(uint32_t ms)
{
    now_ms = ms;
    alive.uptime_ms = ms;
}

void jim_crash_note_pc(uint32_t pc)
{
    alive.main_pc = pc;
}

void jim_crash_power_off(uint32_t ms)
{
    alive.off_ms = ms ? ms : 1u;
}

uint32_t jim_crash_switched_off(void)
{
    return switched_off_ms;
}

void jim_crash_clean(void)
{
    alive.running = 0;
}

int jim_crash_reply(uint16_t value, uint8_t *out, unsigned max)
{
    if (value >= sizeof record) {
        return -1;
    }
    unsigned n = sizeof record - value;
    n = n > max ? max : n;
    const uint8_t *from = (const uint8_t *)&record + value;
    for (unsigned i = 0; i < n; i++) {
        out[i] = from[i];
    }
    return (int)n;
}
