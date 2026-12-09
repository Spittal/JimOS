/*
 * Grants (ADR 0019, ADR 0020 section 1, SAFETY.md S10): what the owner has granted to which module file. Two things
 * can be granted:
 *  - privileges: the file runs as built-in code does (directly, in supervisor mode, memory by role), and is given
 *    every capability its manifest declares;
 *  - each Asked capability (jim/modfile.h's JIM_MODFILE_CAPS_ASKED: "storage", "screen-set"), one by one, to a file
 *    that runs isolated: without the grant the service's table is null.
 * "Manifest asks, owner grants": a manifest may ask ("privileged": true, "capabilities": [...]), only a grant here
 * gives.
 *
 * A grant is a module's id and its file's CRC-32 (the .jmod header's): a file replaced, even with the same id, has
 * none until granted again (the seeder re-grants its own updates). The grants live in the storage's
 * system/privileged, one module a line ('#' starts a comment):
 *
 *     <crc, 8 hex digits> <id> privileged              privileges
 *     grant <crc> <id> <capability>...                 Asked capabilities, by name
 *     deadbeef org.jimos.chef privileged
 *     grant 0123abcd com.example.notes storage screen-set
 *
 * A line with nothing after the id is the format before E273, and means privileged: read so for good, and written
 * with the word the next time the core writes the file. Capabilities have a line of their own kind, starting with
 * "grant", because a JimOS from before E273 reads any line that starts with a CRC as privileges and whatever follows
 * the id as nothing: it must not find a capability's grant there (it skips a line that doesn't start with a CRC). So
 * a line starting with a CRC grants privileges or nothing, here too. A word the core doesn't know is left out (and logged). Read at
 * start and whenever the storage changes, written after a change (once a main-loop pass at most). No module can reach
 * the file: the storage service gives a module its own folder only (data/<id>/); the owner may edit it in disk mode:
 * it's their unit. Main loop only.
 */
#include "privilege.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/modfile.h"
#include "jim/os.h"

#if defined(__bfin__)
#define MAIN_LOOP_DATA __attribute__((section(".sdram")))
#else
#define MAIN_LOOP_DATA
#endif

#define FILE_MAX (JIM_PRIVILEGE_MAX * 104u + 192u)

static struct {
    struct {
        char id[JIM_PRIVILEGE_ID_MAX + 1u];
        uint32_t crc;
        uint32_t caps; /* E273: JIM_MODFILE_CAP_* of the Asked tier granted; JIM_PRIVILEGE_ALL: privileges */
    } grant[JIM_PRIVILEGE_MAX];
    unsigned count;
    int dirty;   /* changed here: to be written */
    int changed; /* a grant came or went since jim_privilege_changed() was last asked */
    char text[FILE_MAX + 1u];
    char names[96]; /* jim_privilege_names' */
} pv MAIN_LOOP_DATA;

/* ADR 0020: the capabilities by name, in the order of their bits from bit 8 (tools/mkjmod.py's CAPABILITIES). */
static const char *const cap_names[] = { "log",    "radio",  "power",      "time",   "input",   "output", "transport",
                                         "screen", "system", "screen-set", "motion", "samples", "storage" };
#define CAP_NAMES (sizeof cap_names / sizeof cap_names[0])

JIM_COLD const char *jim_os_capability_name(uint32_t bit)
{
    for (unsigned i = 0; i < CAP_NAMES; i++) {
        if (bit == 0x100u << i) {
            return cap_names[i];
        }
    }
    return 0;
}

/* The word [text, text + n) as what a grant's line may hold: an Asked capability's bit, JIM_PRIVILEGE_ALL for
 * "privileged", or 0. */
JIM_COLD static uint32_t word_grant(const char *text, uint32_t n)
{
    static const char privileged[] = "privileged";
    uint32_t k = 0;
    while (k < n && privileged[k] && text[k] == privileged[k]) {
        k++;
    }
    if (k == n && !privileged[k]) {
        return JIM_PRIVILEGE_ALL;
    }
    for (unsigned i = 0; i < CAP_NAMES; i++) {
        for (k = 0; k < n && cap_names[i][k] && text[k] == cap_names[i][k]; k++) {
        }
        if (k == n && !cap_names[i][k]) {
            return (0x100u << i) & JIM_MODFILE_CAPS_ASKED;
        }
    }
    return 0;
}

JIM_COLD const char *jim_privilege_names(uint32_t caps)
{
    pv.names[0] = 0;
    for (unsigned i = 0; i < CAP_NAMES; i++) {
        if (caps & (0x100u << i)) {
            jim_str_append(pv.names, (int)sizeof pv.names, pv.names[0] ? " " : "");
            jim_str_append(pv.names, (int)sizeof pv.names, cap_names[i]);
        }
    }
    return pv.names;
}

static int is_hex(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static uint32_t hex_value(char c)
{
    return c <= '9' ? (uint32_t)(c - '0') : (uint32_t)((c | 0x20) - 'a' + 10);
}

JIM_COLD void jim_privilege_reset(void)
{
    pv.count = 0;
    pv.dirty = 0;
    pv.changed = 0;
}

JIM_COLD unsigned jim_privilege_parse(const char *text, uint32_t bytes)
{
    pv.count = 0;
    uint32_t at = 0;
    while (at < bytes) {
        uint32_t end = at;
        while (end < bytes && text[end] != '\n') {
            end++;
        }
        uint32_t i = at;
        while (i < end && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r')) {
            i++;
        }
        int by_name = 0; /* a "grant" line: capabilities; any other: privileges */
        if (end - i > 6u && text[i] == 'g' && text[i + 1u] == 'r' && text[i + 2u] == 'a' && text[i + 3u] == 'n' &&
            text[i + 4u] == 't' && (text[i + 5u] == ' ' || text[i + 5u] == '\t')) {
            by_name = 1;
            i += 5u;
            while (i < end && (text[i] == ' ' || text[i] == '\t')) {
                i++;
            }
        }
        uint32_t crc = 0, digits = 0;
        while (i < end && is_hex(text[i]) && digits < 8u) {
            crc = crc << 4 | hex_value(text[i++]);
            digits++;
        }
        if (digits == 8u && i < end && (text[i] == ' ' || text[i] == '\t') && pv.count < JIM_PRIVILEGE_MAX) {
            while (i < end && (text[i] == ' ' || text[i] == '\t')) {
                i++;
            }
            uint32_t n = 0;
            char *id = pv.grant[pv.count].id;
            while (i < end && text[i] != ' ' && text[i] != '\t' && text[i] != '\r' && text[i] != '#' &&
                   n < JIM_PRIVILEGE_ID_MAX) {
                id[n++] = text[i++];
            }
            id[n] = 0;
            uint32_t caps = 0, words = 0;
            while (n && i < end && text[i] != '#') { /* E273: what is granted, word by word */
                while (i < end && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r')) {
                    i++;
                }
                uint32_t w = i;
                while (w < end && text[w] != ' ' && text[w] != '\t' && text[w] != '\r' && text[w] != '#') {
                    w++;
                }
                if (w > i) {
                    uint32_t g = word_grant(text + i, w - i);
                    /* each kind of line grants its own kind: privileges never on a "grant" line, and a capability
                     * never on a line an older JimOS would read as privileges */
                    g = by_name ? (g == JIM_PRIVILEGE_ALL ? 0u : g) : (g == JIM_PRIVILEGE_ALL ? g : 0u);
                    if (!g) {
                        jim_hal_log(JIM_LOG_WARN, "privilege", "a grant names something that can't be granted: left out");
                    }
                    caps |= g;
                    words++;
                }
                i = w;
            }
            if (n && (caps || (!words && !by_name))) { /* words of which none can be granted: no grant */
                pv.grant[pv.count].caps = words ? caps : JIM_PRIVILEGE_ALL; /* none: the old format, privileged */
                pv.grant[pv.count++].crc = crc;
            }
        }
        at = end + 1u;
    }
    return pv.count;
}

JIM_COLD void jim_privilege_read(void)
{
    const int32_t n = jim_hal_store_read(JIM_PRIVILEGE_FILE, 0, pv.text, FILE_MAX);
    if (n == -2 || pv.dirty) {
        return; /* not ready (kept as it was), or ours is newer and on its way */
    }
    const unsigned before = pv.count;
    uint32_t sum = 0;
    for (unsigned i = 0; i < pv.count; i++) {
        sum += pv.grant[i].crc + (uint32_t)pv.grant[i].id[0] * (i + 1u) + pv.grant[i].caps * 31u;
    }
    jim_privilege_parse(pv.text, n > 0 ? (uint32_t)n : 0u);
    uint32_t now = 0;
    for (unsigned i = 0; i < pv.count; i++) {
        now += pv.grant[i].crc + (uint32_t)pv.grant[i].id[0] * (i + 1u) + pv.grant[i].caps * 31u;
    }
    if (before != pv.count || sum != now) {
        pv.changed = 1;
    }
}

JIM_COLD int jim_privilege_changed(void)
{
    const int c = pv.changed;
    pv.changed = 0;
    return c;
}

JIM_COLD static int find(const char *id)
{
    for (unsigned i = 0; id && i < pv.count; i++) {
        if (jim_str_equal(pv.grant[i].id, id)) {
            return (int)i;
        }
    }
    return -1;
}

JIM_COLD int jim_os_module_granted(const char *id, uint32_t crc)
{
    const int i = find(id);
    return i >= 0 && pv.grant[i].crc == crc && pv.grant[i].caps == JIM_PRIVILEGE_ALL;
}

JIM_COLD uint32_t jim_os_module_granted_caps(const char *id, uint32_t crc)
{
    const int i = find(id);
    return i >= 0 && pv.grant[i].crc == crc ? pv.grant[i].caps & JIM_MODFILE_CAPS_ASKED : 0u;
}

JIM_COLD int jim_privilege_granted_id(const char *id)
{
    const int i = find(id);
    return i >= 0 && pv.grant[i].caps == JIM_PRIVILEGE_ALL;
}

JIM_COLD uint32_t jim_privilege_caps_id(const char *id)
{
    const int i = find(id);
    return i >= 0 ? pv.grant[i].caps & JIM_MODFILE_CAPS_ASKED : 0u;
}

/* `caps` (JIM_PRIVILEGE_ALL: privileges; else Asked capabilities) granted to the file of `id` and `crc`, with what
 * that file has already; another file of that id loses what it had. */
JIM_COLD static int grant(const char *id, uint32_t crc, uint32_t caps)
{
    if (!id || !id[0]) {
        return -1;
    }
    caps = caps == JIM_PRIVILEGE_ALL ? caps : caps & JIM_MODFILE_CAPS_ASKED;
    int i = find(id);
    if (i < 0) {
        if (!caps) {
            return 0;
        }
        if (pv.count >= JIM_PRIVILEGE_MAX) {
            jim_hal_log(JIM_LOG_WARN, "privilege", "too many grants: not kept");
            return -1;
        }
        i = (int)pv.count++;
        jim_str_copy(pv.grant[i].id, (int)sizeof pv.grant[i].id, id);
        pv.grant[i].caps = 0;
    } else if (pv.grant[i].crc != crc) {
        pv.grant[i].caps = 0; /* another file: what the old one was granted isn't this one's */
    } else if ((pv.grant[i].caps | caps) == pv.grant[i].caps) {
        return 0;
    }
    pv.grant[i].crc = crc;
    pv.grant[i].caps |= caps;
    pv.dirty = 1;
    pv.changed = 1;
    char line[160], n[12];
    jim_str_copy(line, sizeof line, "granted ");
    jim_str_append(line, sizeof line, id);
    jim_str_append(line, sizeof line, " (file ");
    jim_hex(n, crc, 8);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, ")");
    if (caps != JIM_PRIVILEGE_ALL) {
        jim_str_append(line, sizeof line, ": ");
        jim_str_append(line, sizeof line, jim_privilege_names(caps));
    }
    jim_hal_log(JIM_LOG_DEBUG, "privilege", line);
    return 0;
}

JIM_COLD int jim_os_module_grant(const char *id, uint32_t crc)
{
    return grant(id, crc, JIM_PRIVILEGE_ALL);
}

JIM_COLD int jim_os_module_grant_caps(const char *id, uint32_t crc, uint32_t caps)
{
    return grant(id, crc, caps);
}

JIM_COLD int jim_os_module_revoke(const char *id)
{
    const int i = find(id);
    if (i < 0) {
        return -1;
    }
    pv.grant[i] = pv.grant[--pv.count];
    pv.dirty = 1;
    pv.changed = 1;
    char line[96];
    jim_str_copy(line, sizeof line, "revoked ");
    jim_str_append(line, sizeof line, id);
    jim_hal_log(JIM_LOG_INFO, "privilege", line);
    return 0;
}

JIM_COLD uint32_t jim_privilege_text(char *out, uint32_t max)
{
    uint32_t n = 0;
    const char *head = "# JimOS grants (ADR 0019, 0020), one module a line.\n"
                       "# <file CRC-32> <module id> privileged          it runs as JimOS's own code\n"
                       "# grant <file CRC-32> <module id> storage ...   the capabilities it asked the owner for\n";
    for (const char *p = head; *p && n + 1u < max; p++) {
        out[n++] = *p;
    }
    for (unsigned i = 0; i < pv.count; i++) {
        char hex[12];
        if (!pv.grant[i].caps) {
            continue; /* nothing granted: no line (a line without words would read as privileged) */
        }
        jim_hex(hex, pv.grant[i].crc, 8);
        for (const char *p = pv.grant[i].caps == JIM_PRIVILEGE_ALL ? "" : "grant "; *p && n + 1u < max; p++) {
            out[n++] = *p; /* capabilities: a line an older JimOS skips (above) */
        }
        for (unsigned k = 0; hex[k] && n + 1u < max; k++) {
            out[n++] = (char)(hex[k] >= 'A' && hex[k] <= 'F' ? hex[k] | 0x20 : hex[k]);
        }
        if (n + 1u < max) {
            out[n++] = ' ';
        }
        for (const char *p = pv.grant[i].id; *p && n + 1u < max; p++) {
            out[n++] = *p;
        }
        const char *what = pv.grant[i].caps == JIM_PRIVILEGE_ALL ? "privileged" : jim_privilege_names(pv.grant[i].caps);
        if (*what && n + 1u < max) {
            out[n++] = ' ';
        }
        for (const char *p = what; *p && n + 1u < max; p++) {
            out[n++] = *p;
        }
        if (n + 1u < max) {
            out[n++] = '\n';
        }
    }
    out[n] = 0;
    return n;
}

JIM_COLD void jim_privilege_tick(void)
{
    if (!pv.dirty) {
        return;
    }
    jim_storage_info info;
    if (jim_hal_storage_info(&info) != 0) {
        pv.dirty = 0; /* no storage here: the grants are this run's */
        return;
    }
    if (!info.ready) {
        return; /* mounting: again next pass */
    }
    const uint32_t n = jim_privilege_text(pv.text, sizeof pv.text);
    if (jim_hal_store_write(JIM_PRIVILEGE_FILE, pv.text, n, 0, 0) != 0) {
        jim_hal_log(JIM_LOG_WARN, "privilege", "the grants couldn't be written: kept until the next start");
    }
    pv.dirty = 0;
}
