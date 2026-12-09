/* The gates (core/os/isolated.def, ADR 0019, E222): a drawing call an isolated module makes, carried out by the core in
 * supervisor mode once its arguments are checked. Each argument by its signature's character (isolated.def); what the
 * call reads through a pointer is copied first, so nothing the module changes meanwhile (its audio callback, which
 * can interrupt this) reaches the call. Main loop only: the platform refuses a gate from the audio path. */
#include "jim/isolate.h"

#include "jim/gfx.h"
#include "jim/path.h"
#include "jim/ui.h"

#if defined(__bfin__)
#define MAIN_LOOP_DATA __attribute__((section(".sdram")))
#else
#define MAIN_LOOP_DATA
#endif

#define STRING_MAX 256u
#define STRINGS 3u
#define PATH_MAX_WORDS 4096u
#define ARGS 10u

typedef void (*any_fn)(void);
typedef uintptr_t (*gate10)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t,
                            uintptr_t, uintptr_t);

static const struct {
    any_fn fn;
    const char *sig;
} gates[] = {
#define JIM_GATE(name, sig) { (any_fn)name, sig },
#define JIM_SUBST(name)
#define JIM_DENY(name)
#include "../isolated.def"
#undef JIM_GATE
#undef JIM_SUBST
#undef JIM_DENY
};

static const struct jim_canvas *canvas_now;
static char strings[STRINGS][STRING_MAX] MAIN_LOOP_DATA;
static int16_t path_words[PATH_MAX_WORDS] MAIN_LOOP_DATA;
static jim_path path_copy MAIN_LOOP_DATA;
static jim_style style_copy MAIN_LOOP_DATA;

void jim_isolate_gate_canvas(const struct jim_canvas *c)
{
    canvas_now = c;
}

static int readable(const void *p, uint32_t bytes)
{
    return jim_isolate_readable(p, bytes);
}

static int copy_string(uintptr_t s, char *out)
{
    if (!s) {
        out[0] = 0;
        return 1;
    }
    const char *from = (const char *)s;
    for (uint32_t i = 0; i < STRING_MAX; i++) {
        if (!readable(from + i, 1)) {
            return 0;
        }
        out[i] = from[i];
        if (!out[i]) {
            return 1;
        }
    }
    return 0; /* no end within reach */
}

static int copy_path(uintptr_t p)
{
    if (!p || !readable((const void *)p, sizeof(jim_path))) {
        return 0;
    }
    path_copy = *(const jim_path *)p;
    if (path_copy.bad) {
        path_copy.used = 0; /* drawn as nothing, as the core's own path would be */
    }
    if (path_copy.used < 0 || path_copy.used > (int)PATH_MAX_WORDS ||
        (path_copy.used && !readable(path_copy.words, (uint32_t)path_copy.used * 2u))) {
        return 0;
    }
    for (int i = 0; i < path_copy.used; i++) {
        path_words[i] = path_copy.words[i];
    }
    path_copy.words = path_words;
    path_copy.max = (int)PATH_MAX_WORDS;
    path_copy.bad = 0;
    return jim_path_check(&path_copy);
}

int jim_isolate_gate_call(uint32_t index, const uintptr_t *args, uintptr_t *ret)
{
    if (index >= sizeof gates / sizeof gates[0]) {
        return -1;
    }
    const char *sig = gates[index].sig;
    uintptr_t a[ARGS] = { 0 };
    uint32_t strings_used = 0;
    for (uint32_t i = 0; i < ARGS; i++) {
        a[i] = args[i];
    }
    for (uint32_t i = 0; sig[i]; i++) {
        switch (sig[i]) {
        case 'c':
            if (!canvas_now || a[i] != (uintptr_t)canvas_now) {
                return -1; /* only the canvas the call was handed */
            }
            break;
        case 'i':
            break;
        case 's':
            if (strings_used >= STRINGS || !copy_string(a[i], strings[strings_used])) {
                return -1;
            }
            a[i] = (uintptr_t)strings[strings_used++];
            break;
        case 'P':
            if (!copy_path(a[i])) {
                return -1;
            }
            a[i] = (uintptr_t)&path_copy;
            break;
        case 'y':
            if (!a[i] || !readable((const void *)a[i], sizeof(jim_style))) {
                return -1;
            }
            style_copy = *(const jim_style *)a[i];
            a[i] = (uintptr_t)&style_copy;
            break;
        case 'I': { /* pixels, then stride, x, y, w, h */
            const int32_t stride = (int32_t)(uint32_t)a[i + 1u], w = (int32_t)(uint32_t)a[i + 4u],
                          h = (int32_t)(uint32_t)a[i + 5u];
            if (w > 0 && h > 0) {
                if (stride < w || stride > 4096 || h > 4096 || (a[i] & 1u) ||
                    !readable((const void *)a[i], ((uint32_t)(h - 1) * (uint32_t)stride + (uint32_t)w) * 2u)) {
                    return -1; /* read when the frame is played: the whole picture must be memory */
                }
            }
            break;
        }
        case 'A': { /* int16 values, as many as argument 7 (jim_ui_scope's ring) */
            const uint32_t n = (uint32_t)a[7];
            if (n > 4096u || (n && (!a[i] || (a[i] & 1u) || !readable((const void *)a[i], n * 2u)))) {
                return -1;
            }
            break;
        }
        default:
            return -1;
        }
    }
    const gate10 service = (gate10)(uintptr_t)gates[index].fn;
    const uintptr_t r = service(a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], a[8], a[9]);
    if (ret) {
        *ret = r;
    }
    return 0;
}

int jim_isolate_gate(uint32_t index, const uint32_t *args, uint32_t *ret)
{
    uintptr_t a[ARGS], r = 0;
    for (uint32_t i = 0; i < ARGS; i++) {
        a[i] = args[i];
    }
    const int ok = jim_isolate_gate_call(index, a, &r);
    if (ret) {
        *ret = (uint32_t)r;
    }
    return ok;
}
