/*
 * Sounds 1-8 and the sound browser (browser.h; issue #41). Main loop only: JIM_COLD, so on the unit it
 * runs from SDRAM through the instruction cache (E95). Its buffers (two sounds, a file, the eight sounds of each
 * channel: about 45 KB) live in SDRAM too (MAIN_LOOP_DATA): L1's core state is nearly full.
 *
 * The user's presets are files in the store (jim/store.h): sounds/<synth|drum>/<module id>/<name>.jsnd.
 */
#include "browser.h"

#include "audio.h"

#include "jim/hal.h"
#include "jim/store.h"
#include "jim/ui.h"
#include "sound.h"

#define USERS_MAX 32 /* user presets listed for an engine */
#define FACTORY_MAX 16
#define ROWS_MAX (1 + FACTORY_MAX + USERS_MAX + 1)
#define ENGINES_MAX JIM_AUDIO_LISTED /* a channel's instruments: every one installed (the column scrolls) */
#define EXT ".jsnd"

enum { ROW_INIT, ROW_FACTORY, ROW_USER, ROW_SAVE };
enum { ASK_NONE, ASK_DELETE, ASK_OVERWRITE };  /* b.confirm: the pop-up asking */
enum { NAME_NONE, NAME_NEW, NAME_RENAME };     /* b.naming: what the text entry names */

/* Where a sound came from: an engine's init (row 0), a factory preset or a user's, by name. */
typedef struct origin {
    const jim_module *module; /* null: from no preset */
    uint8_t user;
    char name[JIM_NAME_MAX + 1u];
} origin;

/* SDRAM, not zeroed (MAIN_LOOP_DATA): each written before it is read; the per-channel ones once `ready` says so. */
static jim_sound loading MAIN_LOOP_DATA;  /* a sound being loaded or kept */
static jim_sound opened MAIN_LOOP_DATA;   /* the sound as the browser opened: what "save new preset" saves */
static uint8_t file[JIM_SOUND_MAX] MAIN_LOOP_DATA;
static char users[USERS_MAX][JIM_NAME_MAX + 1u] MAIN_LOOP_DATA;
static uint8_t slots[2][JIM_SOUNDS][JIM_SOUND_MAX] MAIN_LOOP_DATA; /* sounds 1-8 not in play, as files */
static uint16_t slot_bytes[2][JIM_SOUNDS] MAIN_LOOP_DATA;          /* 0: never picked */
static origin slot_origin[2][JIM_SOUNDS] MAIN_LOOP_DATA;
static origin came_from[2] MAIN_LOOP_DATA;
static const char *left_names[ENGINES_MAX] MAIN_LOOP_DATA;
static const char *right_names[ROWS_MAX] MAIN_LOOP_DATA;
static uint8_t left_marks[ENGINES_MAX] MAIN_LOOP_DATA, right_marks[ROWS_MAX] MAIN_LOOP_DATA;
static jim_ui_text naming MAIN_LOOP_DATA; /* E355: the new preset's name, while b.naming */
static char renaming[JIM_NAME_MAX + 1u] MAIN_LOOP_DATA; /* issue #85: the user's preset being renamed */

/* L1: small, zeroed at start. */
static uint8_t ready[2];
static uint8_t current_slot[2];
static uint32_t generation;
static struct {
    uint8_t open, column, confirm, replaced, naming;
    jim_unit channel;
    unsigned engine; /* the highlighted engine: an index into the channel's instruments */
    unsigned row;    /* the highlighted preset row */
    const jim_module *opened_module; /* the source when it opened: its column has "save new preset" */
    const jim_module *users_of;      /* whose user presets `users` holds */
    unsigned user_count;
} b;

JIM_COLD static int index_of(jim_unit channel)
{
    return channel == JIM_UNIT_DRUM ? 1 : 0;
}

JIM_COLD static void ensure_ready(jim_unit channel)
{
    const int c = index_of(channel);
    if (ready[c]) {
        return;
    }
    for (int i = 0; i < JIM_SOUNDS; i++) {
        slot_bytes[c][i] = 0;
        slot_origin[c][i].module = 0;
    }
    came_from[c].module = 0;
    ready[c] = 1;
}

JIM_COLD static int clamp(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

JIM_COLD static int same(const char *x, const char *y)
{
    while (*x && *x == *y) {
        x++, y++;
    }
    return *x == *y;
}

/* ---- engines and their rows ---- */

JIM_COLD static unsigned engines(const jim_module *const **list)
{
    const unsigned n = jim_os_instruments(b.channel, list);
    return n < ENGINES_MAX ? n : ENGINES_MAX;
}

JIM_COLD static const jim_module *engine(void)
{
    const jim_module *const *list;
    const unsigned n = engines(&list);
    return b.engine < n ? list[b.engine] : 0;
}

JIM_COLD static unsigned factory_count(const jim_module *m)
{
    return m->preset_count < FACTORY_MAX ? m->preset_count : FACTORY_MAX;
}

/* sounds/synth/org.jimos.gears */
JIM_COLD static void dir_of(const jim_module *m, char *out)
{
    jim_str_copy(out, (int)JIM_STORE_PATH_MAX, b.channel == JIM_UNIT_DRUM ? "sounds/drum/" : "sounds/synth/");
    jim_str_append(out, (int)JIM_STORE_PATH_MAX, m->id);
}

/* A preset's name as its file is named (E355): small letters, only the store's characters ([a-z0-9 ._-]). The name
 * itself, capitals and all, is the file's NAME. */
JIM_COLD static void fold(const char *name, char *out)
{
    int n = 0;
    for (; *name && n < (int)JIM_NAME_MAX; name++) {
        const char ch = *name >= 'A' && *name <= 'Z' ? (char)(*name - 'A' + 'a') : *name;
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == ' ' || ch == '-' || ch == '_' ||
            (ch == '.' && n)) {
            out[n++] = ch;
        }
    }
    out[n] = 0;
}

JIM_COLD static void file_of(const char *name, char *out)
{
    char base[JIM_NAME_MAX + 1u];
    fold(name, base);
    jim_str_copy(out, (int)JIM_STORE_NAME_MAX + 1, base);
    jim_str_append(out, (int)JIM_STORE_NAME_MAX + 1, EXT);
}

/* E355: the name inside a preset's file (its NAME, the first chunk: jim_sound_encode), when it is the file's own name
 * with its capitals (`base`, the file's name less EXT); otherwise `base` stays as it is. */
JIM_COLD static void name_inside(const char *dir, const char *file_name, char *base)
{
    uint8_t head[24u + JIM_NAME_MAX];
    const int32_t got = jim_store_read(dir, file_name, 0, head, sizeof head);
    if (got < 25 || head[0] != 'J' || head[1] != 'S' || head[2] != 'N' || head[3] != 'D' || head[16] != 'N' ||
        head[17] != 'A' || head[18] != 'M' || head[19] != 'E' || head[21] || head[22] || head[23]) {
        return;
    }
    const int n = head[20];
    if (n < 1 || n > (int)JIM_NAME_MAX || got < 24 + n) {
        return;
    }
    char inside[JIM_NAME_MAX + 1u], folded[JIM_NAME_MAX + 1u];
    for (int i = 0; i < n; i++) {
        if (head[24 + i] < 0x20u || head[24 + i] > 0x7Eu) {
            return;
        }
        inside[i] = (char)head[24 + i];
    }
    inside[n] = 0;
    fold(inside, folded);
    if (same(folded, base)) {
        jim_str_copy(base, (int)JIM_NAME_MAX + 1, inside);
    }
}

/* The engine's user presets, from the store (name order). */
JIM_COLD static void refresh_users(const jim_module *m)
{
    b.users_of = m;
    b.user_count = 0;
    if (!m) {
        return;
    }
    char dir[JIM_STORE_PATH_MAX + 1u], name[JIM_STORE_NAME_MAX + 1u];
    dir_of(m, dir);
    for (unsigned i = 0; b.user_count < USERS_MAX && jim_store_list(dir, i, name, 0) == 0; i++) {
        int n = 0;
        while (name[n]) {
            n++;
        }
        const int base = n - (int)(sizeof EXT - 1u);
        if (base < 1 || base > (int)JIM_NAME_MAX || !same(name + base, EXT)) {
            continue;
        }
        char *user = users[b.user_count++];
        jim_str_copy(user, base + 1, name);
        name_inside(dir, name, user);
    }
}

JIM_COLD static unsigned user_count(const jim_module *m)
{
    if (b.users_of != m) {
        refresh_users(m);
    }
    return b.user_count;
}

JIM_COLD static unsigned row_count(const jim_module *m)
{
    return m ? 1u + factory_count(m) + user_count(m) + (m == b.opened_module ? 1u : 0u) : 0u;
}

JIM_COLD static int row_kind(const jim_module *m, unsigned row)
{
    const unsigned f = factory_count(m), u = user_count(m);
    return row == 0 ? ROW_INIT : row <= f ? ROW_FACTORY : row <= f + u ? ROW_USER : ROW_SAVE;
}

JIM_COLD static const char *row_name(const jim_module *m, unsigned row)
{
    if (!m) {
        return "";
    }
    switch (row_kind(m, row)) {
    case ROW_INIT: return "init";
    case ROW_FACTORY: return m->presets[row - 1u].name;
    case ROW_USER: return users[row - 1u - factory_count(m)];
    default: return "save new preset";
    }
}

JIM_COLD static int is_current(const jim_module *m, unsigned row)
{
    const origin *o = &came_from[index_of(b.channel)];
    const int kind = m ? row_kind(m, row) : ROW_SAVE;
    return kind != ROW_SAVE && o->module == m && jim_os_slot_module(b.channel, 0) == m &&
           o->user == (kind == ROW_USER) && same(o->name, row_name(m, row));
}

/* The row the channel's sound came from, in engine m's list, or -1. */
JIM_COLD static int current_row(const jim_module *m)
{
    const unsigned rows = row_count(m);
    for (unsigned r = 0; r < rows; r++) {
        if (is_current(m, r)) {
            return (int)r;
        }
    }
    return -1;
}

JIM_COLD static void say(const char *what, const char *a, const char *b2)
{
    char line[JIM_UI_VALUE_MAX];
    jim_str_copy(line, sizeof line, what);
    jim_str_append(line, sizeof line, a);
    jim_str_append(line, sizeof line, b2 ? " / " : "");
    jim_str_append(line, sizeof line, b2 ? b2 : "");
    jim_hal_log(JIM_LOG_INFO, "sound", line);
}

/* A sound file into `loading`: 0, or -1 (with a log line). */
JIM_COLD static int read_sound(const char *dir, const char *name)
{
    char f[JIM_STORE_NAME_MAX + 1u];
    file_of(name, f);
    const int32_t n = jim_store_read(dir, f, 0, file, sizeof file);
    if (n < 0 || jim_sound_decode(&loading, file, (uint32_t)n) != JIM_SOUND_OK) {
        jim_hal_log(JIM_LOG_WARN, "sound", "a preset couldn't be read");
        return -1;
    }
    return 0;
}

/* Loads the highlighted preset into the channel. */
JIM_COLD static void load(void)
{
    const jim_module *m = engine();
    if (!m || b.row >= row_count(m)) {
        return;
    }
    const int kind = row_kind(m, b.row);
    const uint8_t channel = b.channel == JIM_UNIT_DRUM ? JIM_SOUND_DRUM : JIM_SOUND_SYNTH;
    if (kind == ROW_SAVE) {
        return; /* nothing to hear: the row saves */
    }
    if (kind == ROW_USER) {
        char dir[JIM_STORE_PATH_MAX + 1u];
        dir_of(m, dir);
        if (read_sound(dir, row_name(m, b.row)) != 0 || !same(loading.modules[0].id, m->id)) {
            return;
        }
    } else {
        jim_sound_from_preset(&loading, channel, m, kind == ROW_FACTORY ? &m->presets[b.row - 1u] : 0);
    }
    if (jim_sound_apply(b.channel, &loading, 0) != 0) {
        return;
    }
    origin *o = &came_from[index_of(b.channel)];
    o->module = m;
    o->user = kind == ROW_USER;
    jim_str_copy(o->name, (int)sizeof o->name, row_name(m, b.row));
    b.replaced = 1;
    say("loaded ", m->name, o->name);
}

/* 1 if no preset of `dir` has the file `name` would have. */
JIM_COLD static int name_free(const char *dir, const char *name)
{
    char f[JIM_STORE_NAME_MAX + 1u];
    file_of(name, f);
    return jim_store_read(dir, f, 0, file, 1) < 0;
}

/* E355: the name typed, or, when its file is taken, the name cut to fit 12 with " NN" (02 on). */
JIM_COLD static int typed_name(const char *dir, const char *typed, char *out)
{
    if (name_free(dir, typed)) {
        jim_str_copy(out, (int)JIM_NAME_MAX + 1, typed);
        return 0;
    }
    char base[10];
    int n = jim_str_copy(base, (int)sizeof base, typed);
    while (n && base[n - 1] == ' ') {
        base[--n] = 0;
    }
    for (int k = 2; k <= 99; k++) {
        const char number[4] = { ' ', (char)('0' + k / 10), (char)('0' + k % 10), 0 };
        jim_str_copy(out, (int)JIM_NAME_MAX + 1, base);
        jim_str_append(out, (int)JIM_NAME_MAX + 1, number);
        if (name_free(dir, out)) {
            return 0;
        }
    }
    return -1;
}

/* "<engine> NN": the engine's name in the store's characters, cut to fit 12 with the number. */
JIM_COLD static int free_name(const jim_module *m, const char *dir, char *out)
{
    char base[10];
    int n = 0;
    for (const char *p = m->name; *p && n < 9; p++) {
        const char ch = *p >= 'A' && *p <= 'Z' ? (char)(*p - 'A' + 'a') : *p;
        if ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == ' ' || ch == '-' || ch == '_') {
            base[n++] = ch;
        }
    }
    while (n && base[n - 1] == ' ') {
        n--;
    }
    base[n] = 0;
    for (int k = 1; k <= 99; k++) {
        const char number[4] = { ' ', (char)('0' + k / 10), (char)('0' + k % 10), 0 };
        jim_str_copy(out, (int)JIM_NAME_MAX + 1, n ? base : "sound");
        jim_str_append(out, (int)JIM_NAME_MAX + 1, number);
        if (name_free(dir, out)) {
            return 0;
        }
    }
    return -1;
}

/* "save new preset", first: a name, asked for (E355), prefilled with the automatic one. */
JIM_COLD static void ask_name(void)
{
    const jim_module *m = b.opened_module;
    char dir[JIM_STORE_PATH_MAX + 1u], name[JIM_NAME_MAX + 1u];
    if (!m) {
        return;
    }
    dir_of(m, dir);
    if (free_name(m, dir, name) != 0) {
        jim_hal_log(JIM_LOG_WARN, "sound", "no free name: delete some presets");
        return;
    }
    jim_ui_text_begin(&naming, name, (int)JIM_NAME_MAX);
    b.naming = 1;
}

/* The sound as it was when the browser opened, written as the preset `opened.name` of its engine (in `dir`), whose
 * file is made or replaced; then it plays again, from that preset. 0, or -1 (with a log line). */
JIM_COLD static int write_opened(const jim_module *m, const char *dir)
{
    char f[JIM_STORE_NAME_MAX + 1u];
    const int32_t n = jim_sound_encode(&opened, file, sizeof file);
    file_of(opened.name, f);
    if (n < 0 || jim_store_write(dir, f, file, (uint32_t)n) != 0) {
        jim_hal_log(JIM_LOG_WARN, "sound", "the preset couldn't be saved");
        return -1;
    }
    if (b.replaced && jim_sound_apply(b.channel, &opened, 1) == 0) {
        b.replaced = 0; /* the saved sound plays again, as it was */
    }
    origin *o = &came_from[index_of(b.channel)];
    o->module = m;
    o->user = 1;
    jim_str_copy(o->name, (int)sizeof o->name, opened.name);
    refresh_users(m);
    const int row = current_row(m);
    b.row = row >= 0 ? (unsigned)row : b.row;
    return 0;
}

/* Then the sound as it was when the browser opened, as a new preset of its engine, named `typed`. */
JIM_COLD static void save(const char *typed)
{
    const jim_module *m = b.opened_module;
    if (!m) {
        return;
    }
    if (!b.replaced) {
        jim_sound_capture(b.channel, &opened); /* nothing auditioned: its sample (if any) to the library now */
    }
    char dir[JIM_STORE_PATH_MAX + 1u];
    dir_of(m, dir);
    if (typed_name(dir, typed, opened.name) != 0) {
        jim_hal_log(JIM_LOG_WARN, "sound", "no free name: delete some presets");
        return;
    }
    if (write_opened(m, dir) == 0) {
        say("saved ", opened.name, 0);
    }
}

/* Issue #85: a user's preset can be overwritten with the sound the browser opened with (only in that sound's engine's
 * column, the one that saves). */
JIM_COLD static int can_overwrite(const jim_module *m, unsigned row)
{
    return m && m == b.opened_module && row_kind(m, row) == ROW_USER;
}

/* The highlighted preset, overwritten (after asking): the same name and file, the sound the browser opened with. */
JIM_COLD static void overwrite_highlighted(void)
{
    const jim_module *m = engine();
    if (!can_overwrite(m, b.row)) {
        return;
    }
    if (!b.replaced) {
        jim_sound_capture(b.channel, &opened);
    }
    char dir[JIM_STORE_PATH_MAX + 1u];
    dir_of(m, dir);
    jim_str_copy(opened.name, (int)sizeof opened.name, row_name(m, b.row));
    if (write_opened(m, dir) == 0) {
        say("overwrote ", opened.name, 0);
    }
}

/* Issue #85: a user's preset renamed: a name asked for, prefilled with its own. */
JIM_COLD static void ask_rename(void)
{
    const jim_module *m = engine();
    if (!m || row_kind(m, b.row) != ROW_USER) {
        return;
    }
    jim_str_copy(renaming, (int)sizeof renaming, row_name(m, b.row));
    jim_ui_text_begin(&naming, renaming, (int)JIM_NAME_MAX);
    b.naming = NAME_RENAME;
}

/* Wherever a sound is marked as from preset `was` of engine m (the one in play, sounds 1-8), it is from `now`. */
JIM_COLD static void rename_origin(origin *o, const jim_module *m, const char *was, const char *now)
{
    if (o->module == m && o->user && same(o->name, was)) {
        jim_str_copy(o->name, (int)sizeof o->name, now);
    }
}

JIM_COLD static void renamed(const jim_module *m, const char *was, const char *now)
{
    const int c = index_of(b.channel);
    rename_origin(&came_from[c], m, was, now);
    for (int i = 0; i < JIM_SOUNDS; i++) {
        rename_origin(&slot_origin[c][i], m, was, now);
    }
    generation++;
}

/* Then renamed to `typed`: the file read, its NAME changed, written under the new name, the old file removed. A
 * name another preset's file has gets " NN", as when saving. */
JIM_COLD static void rename_preset(const char *typed)
{
    const jim_module *m = engine();
    if (!m) {
        return;
    }
    char dir[JIM_STORE_PATH_MAX + 1u], was_f[JIM_STORE_NAME_MAX + 1u], now_f[JIM_STORE_NAME_MAX + 1u];
    char name[JIM_NAME_MAX + 1u];
    dir_of(m, dir);
    file_of(renaming, was_f);
    file_of(typed, now_f);
    if (same(renaming, typed)) {
        return; /* unchanged */
    }
    const int same_file = same(was_f, now_f); /* only what the file's name drops changed: the same file, again */
    if (same_file) {
        jim_str_copy(name, (int)sizeof name, typed);
    } else if (typed_name(dir, typed, name) != 0) {
        jim_hal_log(JIM_LOG_WARN, "sound", "no free name: delete some presets");
        return;
    }
    if (read_sound(dir, renaming) != 0) {
        return;
    }
    jim_str_copy(loading.name, (int)sizeof loading.name, name);
    file_of(name, now_f);
    const int32_t n = jim_sound_encode(&loading, file, sizeof file);
    if (n < 0 || jim_store_write(dir, now_f, file, (uint32_t)n) != 0) {
        jim_hal_log(JIM_LOG_WARN, "sound", "the preset couldn't be renamed");
        return;
    }
    if (!same_file && jim_store_remove(dir, was_f) != 0) { /* written first: a failure here leaves two, never none */
        jim_hal_log(JIM_LOG_WARN, "sound", "the old preset couldn't be removed");
    }
    renamed(m, renaming, name);
    refresh_users(m);
    for (unsigned r = 0; r < row_count(m); r++) {
        if (row_kind(m, r) == ROW_USER && same(row_name(m, r), name)) {
            b.row = r;
        }
    }
    say("renamed ", renaming, name);
}

JIM_COLD static void delete_highlighted(void)
{
    const jim_module *m = engine();
    if (!m || row_kind(m, b.row) != ROW_USER) {
        return;
    }
    char dir[JIM_STORE_PATH_MAX + 1u], f[JIM_STORE_NAME_MAX + 1u], name[JIM_NAME_MAX + 1u];
    dir_of(m, dir);
    jim_str_copy(name, (int)sizeof name, row_name(m, b.row));
    file_of(name, f);
    if (jim_store_remove(dir, f) != 0) {
        jim_hal_log(JIM_LOG_WARN, "sound", "the preset couldn't be deleted");
        return;
    }
    origin *o = &came_from[index_of(b.channel)];
    if (o->module == m && o->user && same(o->name, name)) {
        o->module = 0; /* the sound stays as it is, from no preset now */
    }
    refresh_users(m);
    b.row = (unsigned)clamp((int)b.row, 0, (int)row_count(m) - 1);
    say("deleted ", name, 0);
}

/* ---- sounds 1-8 ---- */

/* Sound n's starting preset, never picked before: the channel's factory presets in order (sound 2 the first). */
JIM_COLD static void starting_sound(int n)
{
    const jim_module *const *list;
    const unsigned count = engines(&list);
    unsigned total = 0;
    for (unsigned i = 0; i < count; i++) {
        total += factory_count(list[i]);
    }
    if (!count) {
        loading.count = 0;
        return;
    }
    const uint8_t channel = b.channel == JIM_UNIT_DRUM ? JIM_SOUND_DRUM : JIM_SOUND_SYNTH;
    origin *o = &came_from[index_of(b.channel)];
    if (!total) {
        jim_sound_from_preset(&loading, channel, list[0], 0);
        o->module = list[0], o->user = 0;
        jim_str_copy(o->name, (int)sizeof o->name, "init");
        return;
    }
    unsigned k = (unsigned)(n - 1) % total;
    for (unsigned i = 0; i < count; i++) {
        if (k < factory_count(list[i])) {
            jim_sound_from_preset(&loading, channel, list[i], &list[i]->presets[k]);
            o->module = list[i], o->user = 0;
            jim_str_copy(o->name, (int)sizeof o->name, list[i]->presets[k].name);
            return;
        }
        k -= factory_count(list[i]);
    }
}

JIM_COLD void jim_sounds_select(jim_unit channel, int n)
{
    if ((channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) || n < 0 || n >= JIM_SOUNDS) {
        return;
    }
    ensure_ready(channel);
    const int c = index_of(channel), was = current_slot[c];
    if (n == was) {
        return;
    }
    const jim_unit keep = b.channel;
    b.channel = channel;
    if (jim_sound_capture(channel, &loading) == 0) { /* the sound in play, kept (its sample by name; written only if recorded since) */
        const int32_t bytes = jim_sound_encode(&loading, slots[c][was], JIM_SOUND_MAX);
        slot_bytes[c][was] = (uint16_t)(bytes > 0 ? bytes : 0);
        slot_origin[c][was] = came_from[c];
    }
    if (slot_bytes[c][n] && jim_sound_decode(&loading, slots[c][n], slot_bytes[c][n]) == JIM_SOUND_OK) {
        came_from[c] = slot_origin[c][n];
    } else {
        starting_sound(n);
    }
    generation++;
    if (loading.count && jim_sound_apply(channel, &loading, 1) == 0) {
        current_slot[c] = (uint8_t)n;
        char number[2] = { (char)('1' + n), 0 };
        say("sound ", number, 0);
    }
    b.channel = keep;
}

JIM_COLD int32_t jim_sounds_export(jim_unit channel, uint8_t *out, uint32_t max)
{
    if ((channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) || max < 1u) {
        return -1;
    }
    ensure_ready(channel);
    const int c = index_of(channel), now = current_slot[c];
    uint32_t at = 0;
    out[at++] = (uint8_t)now;
    for (int i = 0; i < JIM_SOUNDS; i++) {
        const uint8_t *from = slots[c][i];
        int32_t bytes = slot_bytes[c][i];
        if (max - at < 2u) {
            return -1;
        }
        if (i == now) { /* the one in play, as it is now */
            bytes = jim_sound_capture(channel, &loading) == 0 ? jim_sound_encode(&loading, out + at + 2u, max - at - 2u)
                                                              : 0;
            if (bytes < 0) {
                return -1;
            }
            from = out + at + 2u;
        } else if ((uint32_t)bytes > max - at - 2u) {
            return -1;
        }
        out[at] = (uint8_t)bytes;
        out[at + 1u] = (uint8_t)((uint32_t)bytes >> 8);
        at += 2u;
        if (from != out + at) {
            for (int32_t k = 0; k < bytes; k++) {
                out[at + (uint32_t)k] = from[k];
            }
        }
        at += (uint32_t)bytes;
    }
    return (int32_t)at;
}

JIM_COLD int jim_sounds_import(jim_unit channel, const uint8_t *in, uint32_t bytes)
{
    if ((channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) || bytes < 1u || in[0] >= JIM_SOUNDS) {
        return -1;
    }
    uint32_t at = 1;
    for (int i = 0; i < JIM_SOUNDS; i++) { /* checked whole first: all or nothing */
        if (bytes - at < 2u) {
            return -1;
        }
        const uint32_t n = in[at] | (uint32_t)in[at + 1u] << 8;
        if (n > JIM_SOUND_MAX || n > bytes - at - 2u) {
            return -1;
        }
        at += 2u + n;
    }
    ensure_ready(channel);
    const int c = index_of(channel), now = in[0];
    at = 1;
    for (int i = 0; i < JIM_SOUNDS; i++) {
        const uint32_t n = in[at] | (uint32_t)in[at + 1u] << 8;
        at += 2u;
        for (uint32_t k = 0; k < n; k++) {
            slots[c][i][k] = in[at + k];
        }
        slot_bytes[c][i] = (uint16_t)n;
        slot_origin[c][i].module = 0; /* where it came from isn't kept: the browser opens on its engine */
        at += n;
    }
    came_from[c].module = 0;
    current_slot[c] = (uint8_t)now;
    generation++;
    if (slot_bytes[c][now] && jim_sound_decode(&loading, slots[c][now], slot_bytes[c][now]) == JIM_SOUND_OK) {
        jim_sound_apply(channel, &loading, 1);
    }
    return 0;
}

JIM_COLD int jim_sounds_origin(jim_unit channel, int n, const char **module_id, int *user, const char **name)
{
    if ((channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) || n < 0 || n >= JIM_SOUNDS) {
        return -1;
    }
    ensure_ready(channel);
    const int c = index_of(channel);
    const origin *o = n == current_slot[c] ? &came_from[c] : &slot_origin[c][n];
    if (!o->module || !o->module->id) {
        return -1;
    }
    *module_id = o->module->id;
    *user = o->user;
    *name = o->name;
    return 0;
}

JIM_COLD void jim_sounds_set_origin(jim_unit channel, int n, const char *module_id, int user, const char *name)
{
    if ((channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) || n < 0 || n >= JIM_SOUNDS) {
        return;
    }
    ensure_ready(channel);
    const int c = index_of(channel);
    origin *o = n == current_slot[c] ? &came_from[c] : &slot_origin[c][n];
    o->module = 0;
    const jim_module *const *list;
    const unsigned count = jim_os_instruments(channel, &list);
    for (unsigned i = 0; i < count && module_id; i++) {
        if (list[i]->id && same(list[i]->id, module_id)) {
            o->module = list[i];
        }
    }
    o->user = (uint8_t)(user != 0);
    jim_str_copy(o->name, (int)sizeof o->name, name ? name : "");
    generation++;
}

JIM_COLD uint32_t jim_sounds_generation(void)
{
    return generation;
}

JIM_COLD int jim_sounds_current(jim_unit channel)
{
    return channel == JIM_UNIT_DRUM || channel == JIM_UNIT_SYNTH ? current_slot[index_of(channel)] : 0;
}

/* "MMDD HHMM" from the clock, or "" when it was never set (the date then means nothing). */
JIM_COLD static void dated_name(char *out)
{
    jim_hal_datetime now;
    out[0] = 0;
    if (jim_hal_clock(&now) != 0 || !now.set) {
        return;
    }
    const uint8_t parts[4] = { now.month, now.day, now.hour, now.minute };
    int n = 0;
    for (int i = 0; i < 4; i++) {
        if (i == 2) {
            out[n++] = ' ';
        }
        out[n++] = (char)('0' + parts[i] / 10u % 10u);
        out[n++] = (char)('0' + parts[i] % 10u);
    }
    out[n] = 0;
}

JIM_COLD int jim_sounds_save(jim_unit channel, char out[JIM_NAME_MAX + 1u])
{
    if ((channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) || b.open) {
        return -1; /* the browser's sound is the browser's to save */
    }
    ensure_ready(channel);
    const jim_unit keep = b.channel;
    b.channel = channel;
    int r = -1;
    const jim_module *m = jim_os_slot_module(channel, 0);
    char dir[JIM_STORE_PATH_MAX + 1u], f[JIM_STORE_NAME_MAX + 1u], dated[JIM_NAME_MAX + 1u];
    if (m && jim_sound_capture(channel, &loading) == 0) {
        dir_of(m, dir);
        dated_name(dated);
        if ((dated[0] ? typed_name(dir, dated, loading.name) : free_name(m, dir, loading.name)) != 0) {
            jim_hal_log(JIM_LOG_WARN, "sound", "no free name: delete some presets");
        } else {
            for (char *p = loading.name; *p; p++) { /* in capitals, as a name typed is (E363) */
                *p = *p >= 'a' && *p <= 'z' ? (char)(*p - 'a' + 'A') : *p;
            }
            const int32_t n = jim_sound_encode(&loading, file, sizeof file);
            file_of(loading.name, f);
            if (n < 0 || jim_store_write(dir, f, file, (uint32_t)n) != 0) {
                jim_hal_log(JIM_LOG_WARN, "sound", "the preset couldn't be saved");
            } else {
                origin *o = &came_from[index_of(channel)];
                o->module = m;
                o->user = 1;
                jim_str_copy(o->name, (int)sizeof o->name, loading.name);
                jim_str_copy(out, (int)JIM_NAME_MAX + 1, loading.name);
                b.users_of = 0; /* the browser reads its list anew */
                generation++;
                say("saved ", loading.name, 0);
                r = 0;
            }
        }
    }
    b.channel = keep;
    return r;
}

/* ---- the browser ---- */

JIM_COLD void jim_browser_open(jim_unit channel)
{
    if (channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) {
        return;
    }
    ensure_ready(channel);
    b.open = 1;
    b.channel = channel;
    b.engine = 0;
    b.row = 0;
    b.column = 0;
    b.confirm = ASK_NONE;
    b.naming = NAME_NONE;
    b.replaced = 0;
    b.users_of = 0;
    const jim_module *source = jim_os_slot_module(channel, 0);
    b.opened_module = jim_sound_capture(channel, &opened) == 0 ? source : 0;
    const jim_module *const *list;
    const unsigned n = engines(&list);
    for (unsigned i = 0; i < n; i++) {
        if (list[i] == source) {
            b.engine = i;
        }
    }
    const int row = engine() == source ? current_row(source) : -1;
    if (row >= 0) { /* straight to where it came from */
        b.row = (unsigned)row;
        b.column = 1;
    }
    jim_hal_log(JIM_LOG_INFO, "sound", "browser");
}

JIM_COLD void jim_browser_close(void)
{
    b.open = 0;
}

JIM_COLD void jim_browser_module_replaced(const jim_module *old, const jim_module *now)
{
    if (b.opened_module == old || b.users_of == old) {
        b.open = 0; /* its rows were the old module's */
        b.opened_module = 0;
        b.users_of = 0;
    }
    for (int c = 0; c < 2; c++) {
        if (came_from[c].module == old) {
            came_from[c].module = now;
        }
        for (unsigned i = 0; i < JIM_SOUNDS; i++) {
            if (slot_origin[c][i].module == old) {
                slot_origin[c][i].module = now;
            }
        }
    }
}

JIM_COLD int jim_browser_is_open(void)
{
    return b.open;
}

JIM_COLD const char *jim_browser_current(jim_unit channel)
{
    if ((channel != JIM_UNIT_SYNTH && channel != JIM_UNIT_DRUM) || !ready[index_of(channel)]) {
        return 0;
    }
    const origin *o = &came_from[index_of(channel)];
    return o->module && jim_os_slot_module(channel, 0) == o->module ? o->name : 0;
}

/* Into the highlighted engine's presets: the cursor on the one playing, or the first (whose sound then plays). */
JIM_COLD static void enter_presets(void)
{
    const jim_module *m = engine();
    b.column = 1;
    refresh_users(m); /* the store may have changed since */
    const int row = current_row(m);
    b.row = row >= 0 ? (unsigned)row : 0u;
    if (row < 0 && jim_os_slot_module(b.channel, 0) != m) {
        load(); /* another engine: its init plays, so the keys sound like the column shows */
    }
}

JIM_COLD int jim_browser_input(const jim_input *event, int shift)
{
    if (!b.open) {
        return 0;
    }
    if (b.naming) { /* E355: a preset's name: the text entry takes its keys, the keyboard still plays */
        const int r = jim_ui_text_input(&naming, event, shift);
        if (r == JIM_UI_TEXT_DONE) {
            const int what = b.naming;
            b.naming = NAME_NONE;
            if (what == NAME_RENAME) {
                rename_preset(naming.text);
            } else {
                save(naming.text);
            }
        } else if (r == JIM_UI_TEXT_CANCEL) {
            b.naming = NAME_NONE;
        }
        return r != JIM_UI_TEXT_IGNORED;
    }
    if (b.confirm) { /* the pop-up: every key answers it (an orange click does it), every turn waits */
        if (event->kind == JIM_INPUT_TURN) {
            return 1;
        }
        if (event->id == JIM_KEY_SHIFT) {
            return 0; /* the shell keeps track of shift */
        }
        if (event->kind == JIM_INPUT_KEY_DOWN) {
            if (event->id == JIM_KEY_ENC4 && !shift) {
                if (b.confirm == ASK_OVERWRITE) {
                    overwrite_highlighted();
                } else {
                    delete_highlighted();
                }
            }
            b.confirm = ASK_NONE;
        }
        return 1;
    }
    if (event->kind == JIM_INPUT_TURN) {
        /* Orange scrolls the column the cursor is in, as every list (the owner, 2026-12-03: blue and green no longer
         * scroll the columns); the other encoders turn nothing here */
        if (event->id == JIM_ENCODER_4 && b.column == 0) {
            const jim_module *const *list;
            const unsigned n = engines(&list);
            b.engine = (unsigned)jim_ui_scroll((int)b.engine, event->delta, (int)n);
        } else if (event->id == JIM_ENCODER_4) {
            const unsigned was = b.row, rows = row_count(engine());
            b.row = (unsigned)jim_ui_scroll((int)b.row, event->delta, (int)rows);
            if (b.row != was) {
                load(); /* audition: what is highlighted is what plays */
            }
        }
        return 1;
    }
    if (event->id != JIM_KEY_ENC1 && event->id != JIM_KEY_ENC2 && event->id != JIM_KEY_ENC3 &&
        event->id != JIM_KEY_ENC4) {
        return 0; /* every click is the browser's: the page under it is hidden */
    }
    if (event->kind != JIM_INPUT_KEY_DOWN) {
        return 1;
    }
    const jim_module *m = engine();
    if (event->id == JIM_KEY_ENC4 && b.column == 0) { /* into the engine's presets */
        if (!m) {
            return 1;
        }
        enter_presets();
    } else if (event->id == JIM_KEY_ENC2) { /* issue #85: a user's preset: rename it */
        if (b.column == 1 && !shift) {
            ask_rename();
        }
    } else if (event->id == JIM_KEY_ENC3) { /* issue #85: a user's preset: overwrite it, after asking */
        if (b.column == 1 && !shift && can_overwrite(m, b.row)) {
            b.confirm = ASK_OVERWRITE;
        }
    } else if (event->id == JIM_KEY_ENC4 && shift) { /* a user's preset: delete it, after asking */
        b.confirm = m && row_kind(m, b.row) == ROW_USER ? ASK_DELETE : ASK_NONE;
    } else if (event->id == JIM_KEY_ENC4 && m && row_kind(m, b.row) == ROW_SAVE) {
        ask_name();
    } else if (event->id == JIM_KEY_ENC4) { /* keep it */
        if (!is_current(m, b.row)) {
            load();
        }
        b.open = 0;
    } else if (b.column == 1) { /* blue: back to the engines */
        b.column = 0;
    } else { /* blue on the engines: out, keeping what was loaded last (the owner; the OP-1's way) */
        b.open = 0;
    }
    return 1;
}

JIM_COLD void jim_browser_draw(const jim_canvas *c, const char *mode, int battery, int charging, int help,
                               int help_scroll)
{
    const jim_module *const *list;
    const unsigned n = engines(&list);
    const jim_module *source = jim_os_slot_module(b.channel, 0);
    for (unsigned i = 0; i < n; i++) {
        left_names[i] = list[i]->name;
        left_marks[i] = list[i] == source ? JIM_UI_MARK_CURRENT : 0u;
    }
    const jim_module *m = engine();
    char place[JIM_UI_VALUE_MAX];
    const char number[2] = { (char)('1' + current_slot[index_of(b.channel)]), 0 };
    jim_str_copy(place, sizeof place, "sound ");
    jim_str_append(place, sizeof place, number);
    if (m) {
        jim_str_append(place, sizeof place, " / ");
        jim_str_append(place, sizeof place, m->name);
    }
    if (b.naming) { /* E355: a preset's name, in place of the columns */
        const int rename = b.naming == NAME_RENAME;
        jim_ui_text_draw(c, &naming, rename ? "rename the preset" : "name the new preset");
        jim_ui_bar(c, mode, place, battery, charging, 1, 0); /* a blue click: not saved */
        if (help) {
            jim_ui_hint text_hints[JIM_UI_TEXT_HINTS];
            jim_ui_hints(c, rename ? "rename / name" : "save / name", text_hints,
                         jim_ui_text_hints(text_hints, rename ? "rename it" : "save it"), help_scroll);
        }
        return;
    }
    const unsigned rows = row_count(m);
    for (unsigned r = 0; r < rows; r++) {
        right_names[r] = row_name(m, r);
        right_marks[r] = (uint8_t)((is_current(m, r) ? JIM_UI_MARK_CURRENT : 0u) |
                                   (row_kind(m, r) == ROW_USER ? JIM_UI_MARK_USER : 0u) |
                                   JIM_UI_MARK_CLICK(JIM_ENCODER_4)); /* an orange click keeps it, or saves */
    }
    const jim_ui_column left = { left_names, left_marks, (int)n, (int)b.engine };
    const jim_ui_column right = { right_names, right_marks, (int)rows, (int)b.row };
    jim_ui_columns(c, &left, &right, b.column);
    jim_ui_bar(c, mode, place, battery, charging, 1, 0); /* a blue click goes back */
    static char title[JIM_UI_VALUE_MAX];
    jim_ui_hint hints[8];
    int count = 0;
    if (b.confirm) { /* as the effects list's (E100): a pop-up */
        jim_ui_ask(c, b.confirm == ASK_OVERWRITE ? "overwrite" : "delete", row_name(m, b.row));
        return;
    }
    if (!help) {
        return;
    }
    /* Help, left to right (ui-kit.md): blue's click, then orange's turn and click; titled with where the cursor is. */
    if (b.column == 0) {
        jim_str_copy(title, sizeof title, "sound / ");
        jim_str_append(title, sizeof title, m ? m->name : "");
        hints[count++] = jim_ui_enc_hint(JIM_ENCODER_1, 1, "back", 0);
        hints[count++] = jim_ui_enc_hint(JIM_ENCODER_4, 0, "scroll engines", 0);
        hints[count++] = jim_ui_enc_hint(JIM_ENCODER_4, 1, "its presets", 0);
    } else {
        const int kind = m ? row_kind(m, b.row) : ROW_INIT;
        jim_str_copy(title, sizeof title, m ? m->name : "");
        jim_str_append(title, sizeof title, " / ");
        jim_str_append(title, sizeof title, row_name(m, b.row));
        hints[count++] = jim_ui_enc_hint(JIM_ENCODER_1, 1, "engines", 0);
        if (kind == ROW_USER) { /* issue #85 */
            hints[count++] = jim_ui_enc_hint(JIM_ENCODER_2, 1, "rename it", 0);
        }
        if (can_overwrite(m, b.row)) {
            hints[count++] = jim_ui_enc_hint(JIM_ENCODER_3, 1, "overwrite it", 0);
        }
        hints[count++] = jim_ui_enc_hint(JIM_ENCODER_4, 0, "scroll presets", 0);
        if (kind == ROW_SAVE) {
            hints[count++] = jim_ui_enc_hint(JIM_ENCODER_4, 1, "save it", 0);
            hints[count++] = jim_ui_note_hint("saves the sound you opened with");
        } else {
            hints[count++] = jim_ui_enc_hint(JIM_ENCODER_4, 1, "keep it", kind == ROW_USER ? "delete it" : 0);
            hints[count++] = jim_ui_note_hint("each plays as you scroll");
            if (can_overwrite(m, b.row)) {
                hints[count++] = jim_ui_note_hint("overwrite: with the sound you opened with");
            }
            if (kind == ROW_FACTORY) {
                hints[count++] = jim_ui_note_hint("built in: can't be deleted");
            }
        }
    }
    jim_ui_hints(c, title, hints, count, help_scroll);
}
