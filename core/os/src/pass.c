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

#define STAGES 16u
#define LONG_US 40000u /* a pass past this is logged: E179, drawing may fill two refreshes (33 ms) on its own */
#define SHOWN_US 1000u /* a stage under this is left out of the line */

static struct {
    const char *name[STAGES];
    uint32_t cycles[STAGES];
    uint32_t count, start, last;
} pass PASS_DATA; /* SDRAM isn't zeroed at start: begun before used */

JIM_COLD void jim_os_pass_begin(void)
{
    pass.count = 0;
    pass.start = pass.last = jim_hal_cycles();
}

JIM_COLD void jim_os_pass_mark(const char *stage)
{
    const uint32_t now = jim_hal_cycles();
    if (pass.count < STAGES) {
        pass.name[pass.count] = stage;
        pass.cycles[pass.count] = now - pass.last;
        pass.count++;
    }
    pass.last = now;
}

JIM_COLD void jim_os_pass_end(void)
{
    const uint32_t hz = jim_hal_cycles_hz(), per_us = hz / 1000000u;
    if (!per_us) {
        return;
    }
    const uint32_t total = (jim_hal_cycles() - pass.start) / per_us;
    if (total < LONG_US) {
        return;
    }
    char line[160], n[12];
    jim_str_copy(line, sizeof line, "long pass: us ");
    jim_decimal(n, (int32_t)total);
    jim_str_append(line, sizeof line, n);
    for (uint32_t i = 0; i < pass.count; i++) {
        const uint32_t us = pass.cycles[i] / per_us;
        if (us >= SHOWN_US) {
            jim_str_append(line, sizeof line, ", ");
            jim_str_append(line, sizeof line, pass.name[i]);
            jim_str_append(line, sizeof line, " ");
            jim_decimal(n, (int32_t)us);
            jim_str_append(line, sizeof line, n);
        }
    }
    jim_hal_log(JIM_LOG_INFO, "loop", line);
}
