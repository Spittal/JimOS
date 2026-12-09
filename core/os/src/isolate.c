/* The core's seam for isolated modules (isolate.h, ADR 0019, E220). */
#include "jim/isolate.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/module.h"
#include "jim/os.h"

static const jim_isolation_ops *ops;
static int (*unload_hook)(const char *id, const char *why);
static jim_isolated *watched[JIM_ISOLATED_MAX];

JIM_COLD void jim_os_isolation(const jim_isolation_ops *o)
{
    ops = o;
}

int jim_isolate_active(void)
{
    return ops != 0;
}

JIM_COLD void jim_isolate_set_unload(int (*unload)(const char *id, const char *why))
{
    unload_hook = unload;
}

JIM_COLD int jim_isolate_add(jim_isolated *m)
{
    for (unsigned i = 0; i < JIM_ISOLATED_MAX; i++) {
        if (!watched[i]) {
            watched[i] = m;
            return 0;
        }
    }
    return -1;
}

JIM_COLD void jim_isolate_remove(jim_isolated *m)
{
    for (unsigned i = 0; i < JIM_ISOLATED_MAX; i++) {
        if (watched[i] == m) {
            watched[i] = 0;
        }
    }
}

typedef uint32_t (*direct0)(void);
typedef uint32_t (*direct6)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

int jim_isolate_call(jim_isolated *m, const void *fn, const uint32_t *args, uint32_t nargs, int from_audio,
                     uint32_t *ret)
{
    if (m->dead) {
        return -1;
    }
    uint32_t r = 0;
    if (!ops) { /* nothing to isolate with (the simulator, the host): a direct call */
        uint32_t a[6] = { 0 };
        for (uint32_t i = 0; i < nargs && i < 6u; i++) {
            a[i] = args[i];
        }
        r = ((direct6)(uintptr_t)fn)(a[0], a[1], a[2], a[3], a[4], a[5]);
    } else {
        jim_isolate_end end;
        const uint32_t status =
            ops->call(m->domain, fn, args, nargs, from_audio ? m->budget_audio : m->budget_main, &end);
        if (status != JIM_ISOLATE_RETURNED) {
            m->end = end;
            m->end.status = status;
            m->dead = 1; /* never entered again; the main loop names and unloads it (jim_isolate_service) */
            return -1;
        }
        r = end.ret;
    }
    if (ret) {
        *ret = r;
    }
    return 0;
}

JIM_COLD static const char *why(const jim_isolate_end *e)
{
    if (e->status == JIM_ISOLATE_OVERRUN) {
        return "took too long";
    }
    if (e->status == JIM_ISOLATE_REFUSED) {
        return "couldn't be run isolated";
    }
    if ((e->cause == 0x23u || e->cause == 0x26u) && e->addr >= 0xFFC00000u) {
        return "touched the hardware"; /* MMR space from user mode: 0x23 (PRM rev 2.2 p3-4) */
    }
    switch (e->cause) { /* EXCAUSE (Blackfin; PRM rev 2.2 Table 4-13) */
    case 0x21: return "undefined instruction";
    case 0x22: return "illegal instruction";
    case 0x23: return "wrote outside its memory";
    case 0x24: return "misaligned access";
    case 0x26: return "read outside its memory";
    case 0x2A: return "jumped to a bad address";
    case 0x2B: case 0x2C: return "ran outside its code";
    case 0x2E: return "touched the hardware";
    default: return "faulted";
    }
}

JIM_COLD void jim_isolate_describe(const jim_isolated *m, char *out, uint32_t max)
{
    char n[12];
    jim_str_copy(out, (int)max, why(&m->end));
    if (m->end.status == JIM_ISOLATE_FAULT && m->end.cause != 0x2Eu && m->end.cause != 0x21u) {
        jim_str_append(out, (int)max, " (");
        jim_hex(n, m->end.addr, 8);
        jim_str_append(out, (int)max, n);
        jim_str_append(out, (int)max, ")");
    }
    jim_str_append(out, (int)max, " at ");
    jim_hex(n, m->end.pc, 8);
    jim_str_append(out, (int)max, n);
}

JIM_COLD int jim_isolate_service(void)
{
    int count = 0;
    for (unsigned i = 0; i < JIM_ISOLATED_MAX; i++) {
        jim_isolated *m = watched[i];
        if (!m || !m->dead || m->reported) {
            continue;
        }
        m->reported = 1;
        char text[96], line[48];
        jim_str_copy(text, sizeof text, m->name ? m->name : "a module");
        jim_str_append(text, sizeof text, " stopped: ");
        jim_isolate_describe(m, line, sizeof line);
        jim_str_append(text, sizeof text, line);
        jim_hal_log(JIM_LOG_ERROR, "isolate", text);
        jim_str_copy(line, sizeof line, m->name ? m->name : "a module");
        jim_str_append(line, sizeof line, " stopped");
        char reason[48];
        jim_isolate_describe(m, reason, sizeof reason);
        const char *lines[3] = { line, reason, "unloaded; the rest plays on" };
        jim_os_crash(lines, 3);
        if (unload_hook && m->id) {
            (void)unload_hook(m->id, why(&m->end));
        }
        count++;
    }
    return count;
}
