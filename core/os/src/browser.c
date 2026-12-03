/*
 * The sound browser (browser.h; docs/plans/m5-presets.md). Main loop only: JIM_COLD, so on the unit it runs from SDRAM
 * through the instruction cache (E95), and its one big buffer (a sound, about 5 KB) lives in SDRAM.
 *
 * The presets column: "init" (the module's initial values), then its factory presets. The user's own presets and
 * "save new preset" come with the storage service (jim_store_*).
 */
#include "browser.h"

#include "jim/hal.h"
#include "jim/ui.h"
#include "sound.h"
#include "sound_host.h"

#define ROWS_MAX 40 /* init, factory presets */

static jim_sound loading JIM_OS_SLOW; /* written before every use */

static struct {
    int open;
    jim_unit channel;
    int column;      /* 0 the engines, 1 the presets */
    unsigned engine; /* the highlighted engine: an index into the channel's instruments */
    unsigned row;    /* the highlighted preset: 0 init, 1.. the factory presets */
} b;

/* What each channel's sound came from: the module and its row (0 init, 1.. factory), or no module. */
static struct {
    const jim_module *module;
    unsigned row;
} came_from[2];

JIM_COLD static int index_of(jim_unit channel)
{
    return channel == JIM_UNIT_DRUM ? 1 : 0;
}

JIM_COLD static unsigned engines(const jim_module *const **list)
{
    return jim_os_instruments(b.channel, list);
}

JIM_COLD static const jim_module *engine(void)
{
    const jim_module *const *list;
    const unsigned n = engines(&list);
    return b.engine < n ? list[b.engine] : 0;
}

JIM_COLD static unsigned preset_rows(const jim_module *m)
{
    return m ? 1u + m->preset_count : 0u;
}

JIM_COLD static const char *row_name(const jim_module *m, unsigned row)
{
    return !m ? "" : row == 0 ? "init" : row <= m->preset_count ? m->presets[row - 1u].name : "";
}

/* What the channel holds came from this row of this engine. */
JIM_COLD static int is_current(const jim_module *m, unsigned row)
{
    const int c = index_of(b.channel);
    return came_from[c].module == m && came_from[c].row == row && jim_os_slot_module(b.channel, 0) == m;
}

/* Loads the highlighted preset into the channel. */
JIM_COLD static void load(void)
{
    const jim_module *m = engine();
    if (!m || b.row >= preset_rows(m)) {
        return;
    }
    jim_sound_from_preset(&loading, b.channel == JIM_UNIT_DRUM ? JIM_SOUND_DRUM : JIM_SOUND_SYNTH, m,
                          b.row ? &m->presets[b.row - 1u] : 0);
    if (jim_sound_apply(b.channel, &loading) != 0) {
        return;
    }
    const int c = index_of(b.channel);
    came_from[c].module = m;
    came_from[c].row = b.row;
    char line[JIM_UI_VALUE_MAX];
    jim_str_copy(line, sizeof line, "loaded ");
    jim_str_append(line, sizeof line, m->name);
    jim_str_append(line, sizeof line, " / ");
    jim_str_append(line, sizeof line, row_name(m, b.row));
    jim_hal_log(JIM_LOG_INFO, "sound", line);
}

JIM_COLD void jim_browser_open(jim_unit channel)
{
    if (channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) {
        return;
    }
    b.open = 1;
    b.channel = channel;
    b.engine = 0;
    b.row = 0;
    b.column = 0;
    const jim_module *source = jim_os_slot_module(channel, 0);
    const jim_module *const *list;
    const unsigned n = engines(&list);
    for (unsigned i = 0; i < n; i++) {
        if (list[i] == source) {
            b.engine = i;
        }
    }
    const int c = index_of(channel);
    if (source && came_from[c].module == source) { /* straight to where it came from */
        b.row = came_from[c].row;
        b.column = 1;
    }
    jim_hal_log(JIM_LOG_INFO, "sound", "browser");
}

JIM_COLD void jim_browser_close(void)
{
    b.open = 0;
}

JIM_COLD int jim_browser_is_open(void)
{
    return b.open;
}

JIM_COLD const char *jim_browser_current(jim_unit channel)
{
    if (channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) {
        return 0;
    }
    const int c = index_of(channel);
    const jim_module *m = came_from[c].module;
    return m && jim_os_slot_module(channel, 0) == m ? row_name(m, came_from[c].row) : 0;
}

JIM_COLD static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

JIM_COLD int jim_browser_input(const jim_input *event)
{
    if (!b.open) {
        return 0;
    }
    if (event->kind == JIM_INPUT_TURN) {
        if (event->id != JIM_ENCODER_4) {
            return 1; /* the browser's: blue, green and white turn nothing here */
        }
        if (b.column == 0) {
            const jim_module *const *list;
            const unsigned n = engines(&list);
            b.engine = n ? (unsigned)clamp((int)b.engine + event->delta, 0, (int)n - 1) : 0u;
        } else {
            const unsigned was = b.row, rows = preset_rows(engine());
            b.row = rows ? (unsigned)clamp((int)b.row + event->delta, 0, (int)rows - 1) : 0u;
            if (b.row != was) {
                load(); /* audition: what is highlighted is what plays */
            }
        }
        return 1;
    }
    if (event->id != JIM_KEY_ENC1 && event->id != JIM_KEY_ENC4) {
        return 0;
    }
    if (event->kind != JIM_INPUT_KEY_DOWN) {
        return 1;
    }
    if (event->id == JIM_KEY_ENC4 && b.column == 0) { /* into the engine's presets */
        const jim_module *m = engine();
        if (!m) {
            return 1;
        }
        b.column = 1;
        if (jim_os_slot_module(b.channel, 0) == m && came_from[index_of(b.channel)].module == m) {
            b.row = came_from[index_of(b.channel)].row;
        } else {
            b.row = 0;
            if (jim_os_slot_module(b.channel, 0) != m) {
                load(); /* another engine: its init plays, so the keys sound like the column shows */
            }
        }
    } else if (event->id == JIM_KEY_ENC4) { /* keep it */
        if (!is_current(engine(), b.row)) {
            load();
        }
        b.open = 0;
    } else if (b.column == 1) { /* blue: back to the engines */
        b.column = 0;
    } else { /* blue on the engines: out, keeping what was loaded last (the owner, as stock) */
        b.open = 0;
    }
    return 1;
}

JIM_COLD static jim_ui_hint enc(jim_encoder e, int press, const char *text)
{
    return (jim_ui_hint){ 0, (int8_t)e, (uint8_t)press, JIM_UI_KEY_NONE, text, 0 };
}

JIM_COLD static jim_ui_hint note(const char *text)
{
    return (jim_ui_hint){ 0, -1, 0, JIM_UI_KEY_NONE, text, 0 };
}

JIM_COLD void jim_browser_draw(const jim_canvas *c, const char *mode, int battery, int charging, int help,
                               int help_scroll)
{
    const jim_module *const *list;
    const unsigned n = engines(&list);
    static const char *left_names[8] JIM_OS_SLOW; /* each filled before it is drawn */
    static const char *right_names[ROWS_MAX] JIM_OS_SLOW;
    static uint8_t left_marks[8] JIM_OS_SLOW, right_marks[ROWS_MAX] JIM_OS_SLOW;
    const jim_module *source = jim_os_slot_module(b.channel, 0);
    for (unsigned i = 0; i < n && i < 8u; i++) {
        left_names[i] = list[i]->name;
        left_marks[i] = list[i] == source ? JIM_UI_MARK_CURRENT : 0u;
    }
    const jim_module *m = engine();
    const unsigned rows = preset_rows(m) < ROWS_MAX ? preset_rows(m) : ROWS_MAX;
    for (unsigned r = 0; r < rows; r++) {
        right_names[r] = row_name(m, r);
        right_marks[r] = is_current(m, r) ? JIM_UI_MARK_CURRENT : 0u;
    }
    const jim_ui_column left = { left_names, left_marks, (int)(n < 8u ? n : 8u), (int)b.engine };
    const jim_ui_column right = { right_names, right_marks, (int)rows, (int)b.row };
    jim_ui_columns(c, &left, &right, b.column);
    char place[JIM_UI_VALUE_MAX];
    jim_str_copy(place, sizeof place, "sound");
    if (m) {
        jim_str_append(place, sizeof place, " / ");
        jim_str_append(place, sizeof place, m->name);
    }
    jim_ui_bar(c, mode, place, battery, charging, 1, 0); /* a blue click goes back */
    if (!help) {
        return;
    }
    /* Help, left to right (ui-kit.md): blue's click, then orange's turn and click; titled with where the cursor is. */
    static char title[JIM_UI_VALUE_MAX];
    jim_ui_hint hints[5];
    int count = 0;
    if (b.column == 0) {
        jim_str_copy(title, sizeof title, "sound / ");
        jim_str_append(title, sizeof title, m ? m->name : "");
        hints[count++] = enc(JIM_ENCODER_1, 1, "back");
        hints[count++] = enc(JIM_ENCODER_4, 0, "scroll engines");
        hints[count++] = enc(JIM_ENCODER_4, 1, "its presets");
    } else {
        jim_str_copy(title, sizeof title, m ? m->name : "");
        jim_str_append(title, sizeof title, " / ");
        jim_str_append(title, sizeof title, row_name(m, b.row));
        hints[count++] = enc(JIM_ENCODER_1, 1, "engines");
        hints[count++] = enc(JIM_ENCODER_4, 0, "scroll presets");
        hints[count++] = enc(JIM_ENCODER_4, 1, "keep it");
        hints[count++] = note("each plays as you scroll");
    }
    jim_ui_hints(c, title, hints, count, help_scroll);
}
