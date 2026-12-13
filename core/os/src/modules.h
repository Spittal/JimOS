/* Module files while the OS runs (ADR 0018): the core's side. The public calls are in jim/os.h (jim_os_module_*). */
#ifndef JIM_OS_MODULES_H
#define JIM_OS_MODULES_H

#include <stdint.h>

#include "jim/hal.h"
#include "jim/isolate.h"
#include "jim/modfile.h"
#include "jim/module.h"

/* Each pass of the main loop: frees replaced modules' memory once nothing runs it, and follows the modules folder (a
 * step a pass: loads its new and changed files, unloads the modules whose file went). */
void jim_modules_tick(void);
/* Whether the modules folder has been read once (a saved setup waits for it, so its modules are there). */
int jim_modules_ready(void);
/* Nothing installed, the modules folder read: the screen says so and how to add modules (os.c). */
int jim_modules_none(void);
/* A module a sound or the saved setup names isn't here: said in the log and on screen, with its id. `what`: "an
 * effect", "a source"... */
void jim_modules_missing(const char *what, const char *id);

/* The one way the core calls a module (ADR 0018, "Seams for isolation"; ADR 0019): every call of a module's callback
 * goes through these. A module with privileges (or built in) is called directly, as fast as built in; an isolated one
 * (no privileges: SAFETY.md S10) goes through jim/isolate.h's calls, here and only here. With no isolated module the
 * test is one load. */
#define JIM_MODULE_ISOLATED(m) (__builtin_expect(jim_isolated_count != 0u, 0) && jim_isolate_is(m))
#define JIM_ENTRY static inline __attribute__((always_inline))

JIM_ENTRY void jim_module_call_process(const jim_module *m, void *state, const q31 *in_l, const q31 *in_r, q31 *out_l,
                                       q31 *out_r, uint32_t frames)
{
    if (JIM_MODULE_ISOLATED(m)) {
        jim_isolated_process(m, state, in_l, in_r, out_l, out_r, frames);
        jim_hal_audio_between(); /* E343 */
        return;
    }
    m->process(state, in_l, in_r, out_l, out_r, frames);
    jim_hal_audio_between(); /* E343 */
}
JIM_ENTRY void jim_module_call_idle(const jim_module *m, void *state)
{
    if (JIM_MODULE_ISOLATED(m)) {
        jim_isolated_idle(m, state);
        return;
    }
    m->idle(state);
}
JIM_ENTRY void jim_module_call_draw(const jim_module *m, const void *state, const struct jim_canvas *c)
{
    if (JIM_MODULE_ISOLATED(m)) {
        jim_isolated_draw(m, state, c);
        return;
    }
    m->draw(state, c);
}
JIM_ENTRY void jim_module_call_init(const jim_module *m, void *state, const jim_module_config *config)
{
    if (JIM_MODULE_ISOLATED(m)) {
        jim_isolated_init(m, state, config);
        return;
    }
    m->init(state, config);
}
JIM_ENTRY void jim_module_call_event(const jim_module *m, void *state, const jim_event *event)
{
    if (JIM_MODULE_ISOLATED(m)) {
        jim_isolated_event(m, state, event);
        return;
    }
    m->handle_event(state, event);
}
JIM_ENTRY void jim_module_call_background(const jim_module *m, void *state)
{
    if (JIM_MODULE_ISOLATED(m)) {
        jim_isolated_background(m, state);
        return;
    }
    m->background(state);
}
JIM_ENTRY void jim_module_call_visual(const jim_module *m, const void *state, const struct jim_canvas *c, int x0,
                                      int y0, int x1, int y1)
{
    if (JIM_MODULE_ISOLATED(m)) {
        jim_isolated_visual(m, state, c, x0, y0, x1, y1);
        return;
    }
    m->visual(state, c, x0, y0, x1, y1);
}
JIM_ENTRY int jim_module_call_show(const jim_module *m, const void *state, uint32_t param, char *text, uint32_t max)
{
    return JIM_MODULE_ISOLATED(m) ? jim_isolated_show(m, state, param, text, max) : m->show(state, param, text, max);
}
JIM_ENTRY int jim_module_call_animating(const jim_module *m, const void *state)
{
    return JIM_MODULE_ISOLATED(m) ? jim_isolated_animating(m, state) : m->animating(state);
}
JIM_ENTRY uint32_t jim_module_call_save(const jim_module *m, const void *state, void *out, uint32_t max)
{
    return JIM_MODULE_ISOLATED(m) ? jim_isolated_save(m, state, out, max) : m->save(state, out, max);
}
JIM_ENTRY int jim_module_call_load(const jim_module *m, void *state, const void *in, uint32_t bytes, uint16_t version)
{
    return JIM_MODULE_ISOLATED(m) ? jim_isolated_load(m, state, in, bytes, version) : m->load(state, in, bytes, version);
}
JIM_ENTRY uint32_t jim_module_call_bulk_used(const jim_module *m, const void *state)
{
    return JIM_MODULE_ISOLATED(m) ? jim_isolated_word(m, (const void *)(uintptr_t)m->bulk_used, state)
                                  : m->bulk_used(state);
}
JIM_ENTRY uint32_t jim_module_call_bulk_recording(const jim_module *m, const void *state)
{
    return JIM_MODULE_ISOLATED(m) ? jim_isolated_word(m, (const void *)(uintptr_t)m->bulk_recording, state)
                                  : m->bulk_recording(state);
}
JIM_ENTRY uint32_t jim_module_call_bulk_wanted(const jim_module *m, const void *state)
{
    return JIM_MODULE_ISOLATED(m) ? jim_isolated_word(m, (const void *)(uintptr_t)m->bulk_wanted, state)
                                  : m->bulk_wanted(state);
}
JIM_ENTRY uint32_t jim_module_call_setting(const jim_module *m, const void *state, uint32_t index)
{
    return JIM_MODULE_ISOLATED(m) ? jim_isolated_setting(m, state, index) : m->setting(state, index);
}
JIM_ENTRY uint32_t jim_module_call_notes(const jim_module *m, void *state, uint32_t frames, jim_event *out,
                                         uint32_t max)
{
    return JIM_MODULE_ISOLATED(m) ? jim_isolated_notes(m, state, frames, out, max)
                                  : m->notes(state, frames, out, max);
}
JIM_ENTRY q15 jim_module_call_modulate(const jim_module *m, void *state, uint32_t frames)
{
    return JIM_MODULE_ISOLATED(m) ? jim_isolated_modulate(m, state, frames) : m->modulate(state, frames);
}
JIM_ENTRY const jim_controls *jim_module_call_controls(const jim_module *m, const void *state)
{
    return JIM_MODULE_ISOLATED(m) ? jim_isolated_controls(m, state) : m->controls(state);
}
/* The multitrack's process() while a mixer mixes its tracks (E285: the tracks service's state has them lent), in place
 * over the live sound `l`, `r`. Called directly it writes the core's `tracks`; isolated it writes them in its call's
 * exchange, which the core copies to `tracks` after. */
JIM_ENTRY void jim_module_call_multitrack(const jim_module *m, void *state, q31 *l, q31 *r, uint32_t frames,
                                          q31 *const *tracks, uint32_t count)
{
    if (JIM_MODULE_ISOLATED(m)) {
        jim_isolated_multitrack(m, state, l, r, frames, tracks, count);
        return;
    }
    m->process(state, l, r, l, r, frames);
}

/* os.c's: a word in the bottom bar for a few seconds (`first` then `second`). */
void jim_os_say(const char *first, const char *second);
/* os.c's: a frame drawn at the frame clock's next turn, whatever changed or didn't (asleep and in standby too: its
 * own screen). */
void jim_os_redraw(void);
/* os.c's: `old` is gone, `now` (or null) took its places: what the screen holds of `old` follows. */
void jim_os_module_replaced(const jim_module *old, const jim_module *now);

#endif
