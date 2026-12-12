/* The main loop's long passes, by stage (E146): what made a pass slow, logged when one is. */
#include "jim/gfx.h" /* jim_str_copy, jim_decimal */
#include "jim/hal.h"
#include "jim/module.h"
#include "jim/os.h"

#if defined(__bfin__)
#define PASS_DATA __attribute__((section(".sdram"))) /* main loop only: SDRAM, not L1 */
#else
#define PASS_DATA
#endif

#define STAGES 24u
#define LONG_US 40000u /* a pass past this is logged: E179, drawing may fill two refreshes (33 ms) on its own */
#define SHOWN_US 1000u /* a stage under this is left out of the line */

static struct {
    const char *name[STAGES];
    uint32_t cycles[STAGES];
    uint32_t count, start, last;
    /* E306: the longest pass since the last report, by stage */
    const char *worst_name[STAGES];
    uint32_t worst_cycles[STAGES];
    uint32_t worst_count, worst_total;
    /* E395: every pass's stages added up since the last report (cycles / 256), by name: where the loop's time goes */
    const char *sum_name[STAGES];
    uint32_t sum[STAGES];
    uint32_t sums, sum_from;
} pass PASS_DATA; /* SDRAM isn't zeroed at start: begun before used */

/* "N, stage n, ..." appended: the pass's time in us, then its stages of SHOWN_US or more. */
JIM_COLD static void stages(char *line, int max, uint32_t total_us, const char *const *name, const uint32_t *cycles,
                            uint32_t count, uint32_t per_us)
{
    char n[12];
    jim_decimal(n, (int32_t)total_us);
    jim_str_append(line, max, n);
    for (uint32_t i = 0; i < count; i++) {
        const uint32_t us = cycles[i] / per_us;
        if (us >= SHOWN_US) {
            jim_str_append(line, max, ", ");
            jim_str_append(line, max, name[i]);
            jim_str_append(line, max, " ");
            jim_decimal(n, (int32_t)us);
            jim_str_append(line, max, n);
        }
    }
}

JIM_COLD void jim_os_pass_begin(void)
{
    pass.count = 0;
    pass.start = pass.last = jim_hal_cycles();
    if (pass.sums > STAGES) { /* SDRAM as it was found at start */
        pass.sums = 0;
        pass.sum_from = pass.start;
    }
}

JIM_COLD void jim_os_pass_mark(const char *stage)
{
    const uint32_t now = jim_hal_cycles();
    if (pass.count < STAGES) {
        pass.name[pass.count] = stage;
        pass.cycles[pass.count] = now - pass.last;
        pass.count++;
    }
    uint32_t at = pass.count - 1u; /* its place in the pass is nearly always its place in the sums */
    if (at >= pass.sums || pass.sum_name[at] != stage) {
        for (at = 0; at < pass.sums && pass.sum_name[at] != stage; at++) {
        }
        if (at == pass.sums && pass.sums < STAGES) {
            pass.sum_name[at] = stage;
            pass.sum[at] = 0;
            pass.sums++;
        }
    }
    if (at < pass.sums) {
        pass.sum[at] += (now - pass.last) >> 8;
    }
    pass.last = now;
}

JIM_COLD void jim_os_pass_end(void)
{
    const uint32_t hz = jim_hal_cycles_hz(), per_us = hz / 1000000u;
    if (!per_us) {
        return;
    }
    const uint32_t cycles = jim_hal_cycles() - pass.start, total = cycles / per_us;
    if (cycles > pass.worst_total || pass.worst_count > STAGES) { /* (the second: SDRAM as it was found at start) */
        pass.worst_total = cycles;
        pass.worst_count = pass.count;
        for (uint32_t i = 0; i < pass.count; i++) {
            pass.worst_name[i] = pass.name[i];
            pass.worst_cycles[i] = pass.cycles[i];
        }
    }
    if (total < LONG_US) {
        return;
    }
    char line[160];
    jim_str_copy(line, sizeof line, "long pass: us ");
    stages(line, (int)sizeof line, total, pass.name, pass.cycles, pass.count, per_us);
    jim_hal_log(JIM_LOG_INFO, "loop", line);
}

JIM_COLD void jim_os_pass_report(void)
{
    static char line[320] PASS_DATA; /* not on the stack: the platform's report calls this under its own buffers */
    const uint32_t per_us = jim_hal_cycles_hz() / 1000000u;
    if (per_us && pass.worst_count <= STAGES) {
        jim_str_copy(line, (int)sizeof line, "longest pass: us ");
        stages(line, (int)sizeof line, pass.worst_total / per_us, pass.worst_name, pass.worst_cycles, pass.worst_count,
               per_us);
        jim_hal_log(JIM_LOG_INFO, "loop", line);
    }
    pass.worst_total = 0;
    pass.worst_count = 0;
    const uint32_t now = jim_hal_cycles(), span = (now - pass.sum_from) >> 8;
    if (pass.sums <= STAGES && span >= 1000u) {
        char n[12];
        jim_str_copy(line, (int)sizeof line, "stages per mille:");
        for (uint32_t i = 0; i < pass.sums; i++) {
            const uint32_t share = pass.sum[i] / (span / 1000u);
            if (share) {
                jim_str_append(line, (int)sizeof line, line[17] ? ", " : " ");
                jim_str_append(line, (int)sizeof line, pass.sum_name[i]);
                jim_str_append(line, (int)sizeof line, " ");
                jim_decimal(n, (int32_t)share);
                jim_str_append(line, (int)sizeof line, n);
            }
        }
        jim_hal_log(JIM_LOG_INFO, "loop", line);
    }
    pass.sums = 0;
    pass.sum_from = now;
}
