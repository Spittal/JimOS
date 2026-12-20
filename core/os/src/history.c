/*
 * The undo history (history.h; issue #127).
 */
#include "history.h"

#include "jim/module.h" /* JIM_COLD: main loop only, so in SDRAM on the unit (E95) */
#include "jim/os.h"     /* JIM_CHAIN_MAX */
#include "sdram.h"

static struct {
    jim_history_entry steps[JIM_HISTORY_MAX];
    unsigned count, cursor;
    uint8_t open; /* the last step may still grow (its turn going on) */
    void (*dropped)(const jim_history_entry *step);
} h MAIN_LOOP_DATA;

JIM_COLD static void copy_name(char *to, const char *from)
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

JIM_COLD void jim_history_on_drop(void (*dropped)(const jim_history_entry *step))
{
    h.dropped = dropped;
}

JIM_COLD static void drop(const jim_history_entry *step)
{
    if (h.dropped) {
        h.dropped(step);
    }
}

/* Room for a new step at the end: what was undone dropped, and the oldest past the limit. */
JIM_COLD static jim_history_entry *new_step(void)
{
    for (unsigned i = h.cursor; i < h.count; i++) { /* back in time and changed: what was undone can't be done again */
        drop(&h.steps[i]);
    }
    if (h.cursor < h.count) {
        h.count = h.cursor;
        h.open = 0;
    }
    if (h.count == JIM_HISTORY_MAX) { /* full: the oldest goes */
        drop(&h.steps[0]);
        for (unsigned i = 1; i < JIM_HISTORY_MAX; i++) {
            h.steps[i - 1u] = h.steps[i];
        }
        h.count--;
    }
    h.cursor = h.count + 1u;
    return &h.steps[h.count++];
}

JIM_COLD void jim_history_param(const void *module, unsigned unit, unsigned place, unsigned param, uint16_t before,
                                uint16_t after, uint32_t now_ms, const char *module_name, const char *name)
{
    if (h.open && h.count && h.cursor == h.count) {
        jim_history_entry *last = &h.steps[h.count - 1u];
        if (last->kind == JIM_HISTORY_PARAM && last->module == module && last->unit == unit && last->place == place &&
            last->param == param && now_ms - last->at_ms < JIM_HISTORY_SETTLE_MS) {
            last->after = after; /* the same turn: one step */
            last->at_ms = now_ms;
            return;
        }
    }
    jim_history_entry *s = new_step();
    s->module = module;
    s->unit = (uint8_t)unit;
    s->place = (uint8_t)place;
    s->kind = JIM_HISTORY_PARAM;
    s->param = (uint8_t)param;
    s->before = before;
    s->after = after;
    s->at_ms = now_ms;
    copy_name(s->module_name, module_name);
    copy_name(s->name, name);
    h.open = 1;
}

JIM_COLD void jim_history_module(const void *module, unsigned unit, unsigned place, uint16_t id,
                                 const char *module_name, const char *name)
{
    jim_history_entry *s = new_step();
    s->module = module;
    s->unit = (uint8_t)unit;
    s->place = (uint8_t)place;
    s->kind = JIM_HISTORY_MODULE;
    s->param = 0;
    s->before = id;
    s->after = 0;
    s->at_ms = 0;
    copy_name(s->module_name, module_name);
    copy_name(s->name, name);
    h.open = 0;
}

JIM_COLD unsigned jim_history_count(void)
{
    return h.count;
}

JIM_COLD unsigned jim_history_cursor(void)
{
    return h.cursor;
}

JIM_COLD const jim_history_entry *jim_history_at(unsigned i)
{
    return i < h.count ? &h.steps[i] : 0;
}

JIM_COLD void jim_history_set_cursor(unsigned cursor)
{
    h.cursor = cursor > h.count ? h.count : cursor;
    h.open = 0;
}

JIM_COLD void jim_history_prune(int (*gone)(const jim_history_entry *step))
{
    unsigned kept = 0, cursor = h.cursor;
    for (unsigned i = 0; i < h.count; i++) {
        if (gone(&h.steps[i])) {
            cursor -= i < h.cursor ? 1u : 0u;
            drop(&h.steps[i]); /* its module told, if it is still there */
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

static unsigned follow_unit, follow_place;

JIM_COLD static int at_removed(const jim_history_entry *step)
{
    return step->unit == follow_unit && step->place == follow_place;
}

JIM_COLD void jim_history_forget(unsigned unit, unsigned place)
{
    follow_unit = unit;
    follow_place = place;
    jim_history_prune(at_removed);
}

JIM_COLD void jim_history_follow(unsigned unit, unsigned place, unsigned other, int how)
{
    if (how < 0) { /* its steps leave with it (nothing to tell: it is gone) */
        follow_unit = unit;
        follow_place = place;
        jim_history_prune(at_removed);
    }
    for (unsigned i = 0; i < h.count; i++) {
        uint8_t *at = &h.steps[i].place;
        if (h.steps[i].unit != unit || *at == 0 || *at > JIM_CHAIN_MAX) {
            continue;
        }
        if (how > 0 && *at >= place) {
            (*at)++;
        } else if (how < 0 && *at > place) {
            (*at)--;
        } else if (how == 0 && (*at == place || *at == other)) {
            *at = *at == place ? (uint8_t)other : (uint8_t)place;
        }
    }
}
