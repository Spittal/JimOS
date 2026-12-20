/*
 * The undo history (history.h; issue #127).
 */
#include "history.h"

#include "jim/module.h" /* JIM_COLD: main loop only, so in SDRAM on the unit (E95) */
#include "sdram.h"

static struct {
    jim_history_step steps[JIM_HISTORY_MAX];
    unsigned count, cursor;
    uint8_t open; /* the last step may still grow (its turn going on) */
} h MAIN_LOOP_DATA;

static void copy_name(char *to, const char *from)
{
    unsigned i = 0;
    for (; from && from[i] && i < JIM_HISTORY_NAME - 1u; i++) {
        to[i] = from[i];
    }
    to[i] = 0;
}

JIM_COLD void jim_history_clear(void)
{
    h.count = h.cursor = 0;
    h.open = 0;
}

JIM_COLD void jim_history_close(void)
{
    h.open = 0;
}

JIM_COLD void jim_history_param(const void *module, unsigned unit, unsigned place, unsigned param, uint16_t before,
                                uint16_t after, uint32_t now_ms, const char *module_name, const char *name)
{
    if (h.cursor < h.count) { /* back in time and changed: what was undone can't be done again */
        h.count = h.cursor;
        h.open = 0;
    }
    if (h.open && h.count) {
        jim_history_step *last = &h.steps[h.count - 1u];
        if (last->module == module && last->unit == unit && last->place == place && last->param == param &&
            now_ms - last->at_ms < JIM_HISTORY_SETTLE_MS) {
            last->after = after; /* the same turn: one step */
            last->at_ms = now_ms;
            return;
        }
    }
    if (h.count == JIM_HISTORY_MAX) { /* full: the oldest goes */
        for (unsigned i = 1; i < JIM_HISTORY_MAX; i++) {
            h.steps[i - 1u] = h.steps[i];
        }
        h.count--;
    }
    jim_history_step *s = &h.steps[h.count++];
    s->module = module;
    s->unit = (uint8_t)unit;
    s->place = (uint8_t)place;
    s->param = (uint8_t)param;
    s->pad = 0;
    s->before = before;
    s->after = after;
    s->at_ms = now_ms;
    copy_name(s->module_name, module_name);
    copy_name(s->name, name);
    h.cursor = h.count;
    h.open = 1;
}

JIM_COLD unsigned jim_history_count(void)
{
    return h.count;
}

JIM_COLD unsigned jim_history_cursor(void)
{
    return h.cursor;
}

JIM_COLD const jim_history_step *jim_history_at(unsigned i)
{
    return i < h.count ? &h.steps[i] : 0;
}

JIM_COLD void jim_history_set_cursor(unsigned cursor)
{
    h.cursor = cursor > h.count ? h.count : cursor;
    h.open = 0;
}

JIM_COLD void jim_history_prune(int (*gone)(const jim_history_step *step))
{
    unsigned kept = 0, cursor = h.cursor;
    for (unsigned i = 0; i < h.count; i++) {
        if (gone(&h.steps[i])) {
            cursor -= i < h.cursor ? 1u : 0u;
            continue;
        }
        h.steps[kept++] = h.steps[i];
    }
    if (kept != h.count) {
        h.open = 0;
    }
    h.count = kept;
    h.cursor = cursor;
}
