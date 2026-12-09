/* The log service (ADR 0020, section 2; E240): a module's lines into JimOS's log, each prefixed with its id, rate-limited
 * per module. The first service: a table in the module's config (jim/module.h's jim_log_service), given only to a
 * module declaring the capability "log" (Open: always granted).
 *
 * Who wrote a line: the table. Each module (by id) has its own, here, so a privileged module's direct call names its
 * module; an isolated module's write goes through its call's exchange instead (isolate.c), and the core names the module
 * whose call it was, whatever table it passed.
 *
 * Where it's written: by the main loop's next pass (jim_log_tick). A write only copies the line into a queue, one for the
 * audio path (process(), an event there) and one for the main loop, so a module's call stays short and shallow
 * wherever it is made (jim_hal_log is never the audio path's, and never on a module's stack). The rate limit is a
 * bucket per module,
 * kept by the main loop alone: JIM_LOG_RATE lines a second, JIM_LOG_BURST at once; a line over it is dropped and
 * counted, and the count said ("N lines suppressed") before the next line let through, or by the next pass that could.
 * A line is at most JIM_LOG_LINE_MAX characters, its control characters spaces: a module can't write a line that looks
 * like another's. */
#include "log.h"

#include "audio.h"
#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/modfile.h"
#include "jim/os.h"

#if defined(__bfin__)
#define MAIN_LOOP_DATA __attribute__((section(".sdram"))) /* main loop's (the audio path only queues): SDRAM */
#else
#define MAIN_LOOP_DATA
#endif

#define LOG_MODULES 48u /* modules (by id) given a table since start: more than load at once, ids never reused */
#define AUDIO_LINES 8u  /* lines the audio path may queue between two main-loop passes (a power of two) */
#define MAIN_LINES 32u  /* the main loop's, between two passes: a burst's worth (a power of two) */
#define TOKEN 1000u     /* a line's cost in the bucket: milli-lines */

typedef struct {
    jim_log_service service; /* the table handed to the module: first, so the table is the entry */
    const jim_module *m;     /* the descriptor it was last given to (an isolated call's lines are found by it) */
    char id[JIM_MODFILE_ID_MAX + 1u];
    uint32_t bucket; /* milli-lines, at most JIM_LOG_BURST lines */
    uint32_t at_ms;  /* when the bucket was last filled */
    uint32_t suppressed;
    uint8_t used;
} entry_t;

typedef struct {
    const entry_t *who;
    uint32_t level;
    char text[JIM_LOG_LINE_MAX + 1u];
} queued_t;

static entry_t entries[LOG_MODULES] MAIN_LOOP_DATA;
typedef struct {
    volatile uint32_t head, lost; /* its writer's */
    uint32_t tail, lost_said;     /* the main loop's */
} queue_t;

/* All in SDRAM, zeroed at start (L1's banks are full; a line is written rarely). */
static queue_t audio_queue MAIN_LOOP_DATA, main_queue MAIN_LOOP_DATA;
static queued_t audio_lines[AUDIO_LINES] MAIN_LOOP_DATA, main_lines[MAIN_LINES] MAIN_LOOP_DATA;
static uint32_t now_ms MAIN_LOOP_DATA;
static uint8_t full_said MAIN_LOOP_DATA;

/* At most JIM_LOG_LINE_MAX characters of `from`, control characters as spaces, ending in 0. */
static void clean(char *to, const char *from)
{
    uint32_t n = 0;
    for (; from && from[n] && n < JIM_LOG_LINE_MAX; n++) {
        const unsigned char c = (unsigned char)from[n];
        to[n] = (char)(c < 0x20u || c == 0x7Fu ? ' ' : c);
    }
    to[n] = 0;
}

static entry_t *entry_of(const jim_log_service *log)
{
    for (unsigned i = 0; i < LOG_MODULES; i++) {
        if (entries[i].used && &entries[i].service == log) {
            return &entries[i];
        }
    }
    return 0;
}

static void fill(entry_t *e)
{
    const uint32_t elapsed = now_ms - e->at_ms;
    const uint32_t most = JIM_LOG_BURST * TOKEN;
    e->at_ms = now_ms;
    e->bucket = elapsed >= most / JIM_LOG_RATE || e->bucket + elapsed * JIM_LOG_RATE >= most
                    ? most
                    : e->bucket + elapsed * JIM_LOG_RATE;
}

JIM_COLD static void say_suppressed(entry_t *e)
{
    char line[48], number[12];
    jim_decimal(number, (int32_t)e->suppressed);
    jim_str_copy(line, (int)sizeof line, number);
    jim_str_append(line, (int)sizeof line, e->suppressed == 1u ? " line suppressed" : " lines suppressed");
    jim_str_append(line, (int)sizeof line, " (over its rate)");
    jim_hal_log(JIM_LOG_WARN, e->id, line);
    e->suppressed = 0;
}

/* Main loop: the line written, or dropped and counted. `text` is clean. */
JIM_COLD static int emit(entry_t *e, uint32_t level, const char *text)
{
    fill(e);
    if (e->bucket < TOKEN) {
        e->suppressed++;
        return -1;
    }
    e->bucket -= TOKEN;
    if (e->suppressed) {
        say_suppressed(e);
    }
    jim_hal_log(level > JIM_LOG_ERROR ? JIM_LOG_ERROR : (jim_log_level)level, e->id, text);
    return 0;
}

/* The line queued for the main loop: the audio path's queue or the main loop's, each with one writer. */
static int put(entry_t *e, uint32_t level, const char *text)
{
    const int audio = jim_audio_in_path();
    queue_t *q = audio ? &audio_queue : &main_queue;
    const uint32_t size = audio ? AUDIO_LINES : MAIN_LINES;
    const uint32_t h = q->head;
    if (h - q->tail >= size) {
        q->lost = q->lost + 1u;
        return -1;
    }
    queued_t *line = &(audio ? audio_lines : main_lines)[h & (size - 1u)];
    line->who = e;
    line->level = level;
    clean(line->text, text);
    __asm__ volatile("" ::: "memory"); /* written before the main loop can see it */
    q->head = h + 1u;
    return 0;
}

/* jim_log_service.write for a module called directly (privileged): its table names it. */
static int write_line(const jim_log_service *log, uint32_t level, const char *text)
{
    entry_t *e = entry_of(log);
    return e ? put(e, level, text) : -1;
}

int jim_log_from(const jim_module *m, uint32_t level, const char *text)
{
    for (unsigned i = 0; m && i < LOG_MODULES; i++) {
        if (entries[i].used && entries[i].m == m) {
            return put(&entries[i], level, text);
        }
    }
    return -1;
}

JIM_COLD const jim_log_service *jim_log_given(const jim_module *m)
{
    if (!m || !m->id || !(jim_os_module_capabilities(m) & JIM_MODFILE_CAP_LOG)) {
        return 0;
    }
    entry_t *free_one = 0;
    for (unsigned i = 0; i < LOG_MODULES; i++) {
        entry_t *e = &entries[i];
        if (e->used && jim_str_equal(e->id, m->id)) {
            e->m = m; /* a new file of the same id: the same table, its count and bucket going on */
            return &e->service;
        }
        if (!e->used && !free_one) {
            free_one = e;
        }
    }
    if (!free_one) {
        if (!full_said) {
            full_said = 1;
            jim_hal_log(JIM_LOG_WARN, "log", "the log service's modules are all taken: no log for more");
        }
        return 0;
    }
    free_one->service.write = write_line;
    free_one->m = m;
    jim_str_copy(free_one->id, (int)sizeof free_one->id, m->id);
    free_one->bucket = JIM_LOG_BURST * TOKEN;
    free_one->at_ms = now_ms;
    free_one->suppressed = 0;
    free_one->used = 1;
    return &free_one->service;
}

JIM_COLD static void drain(queue_t *q, queued_t *lines, uint32_t size, const char *where)
{
    while (q->tail != q->head) {
        queued_t *line = &lines[q->tail & (size - 1u)];
        (void)emit((entry_t *)(uintptr_t)line->who, line->level, line->text);
        __asm__ volatile("" ::: "memory"); /* read before its writer may write it again */
        q->tail++;
    }
    const uint32_t lost = q->lost;
    if (lost != q->lost_said) {
        char text[80], number[12];
        jim_decimal(number, (int32_t)(lost - q->lost_said));
        jim_str_copy(text, (int)sizeof text, number);
        jim_str_append(text, (int)sizeof text, " module lines from ");
        jim_str_append(text, (int)sizeof text, where);
        jim_str_append(text, (int)sizeof text, " lost (its queue was full)");
        jim_hal_log(JIM_LOG_WARN, "log", text);
        q->lost_said = lost;
    }
}

JIM_COLD void jim_log_tick(uint32_t now)
{
    now_ms = now;
    drain(&main_queue, main_lines, MAIN_LINES, "the main loop");
    drain(&audio_queue, audio_lines, AUDIO_LINES, "the audio path");
    for (unsigned i = 0; i < LOG_MODULES; i++) { /* a count a quiet module would never get to say */
        entry_t *e = &entries[i];
        if (e->used && e->suppressed) {
            fill(e);
            if (e->bucket >= TOKEN) {
                say_suppressed(e);
            }
        }
    }
}
