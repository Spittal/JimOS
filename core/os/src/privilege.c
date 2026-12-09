/*
 * Privileges (ADR 0019, SAFETY.md S10): which module files the owner lets run as built-in code does (directly, in
 * supervisor mode, memory by role), all others isolated. "Manifest asks, owner grants": a module's manifest may ask
 * ("privileged": true, the .jmod header's requests), but only a grant here makes it so.
 *
 * A grant is a module's id and its file's CRC-32 (the .jmod header's): a file replaced, even with the same id, has none
 * until granted again (the seeder re-grants its own updates). The grants live in the storage's system/privileged, one a
 * line, "<crc, 8 hex digits> <id>" ('#' starts a comment), read at start and whenever the storage changes, written
 * after a change (once a main-loop pass at most). No module can reach the file: a module has no storage call (the
 * export table, ADR 0018); the owner may edit it in disk mode: it's their unit. Main loop only.
 */
#include "privilege.h"

#include "jim/gfx.h"
#include "jim/hal.h"
#include "jim/os.h"

#if defined(__bfin__)
#define MAIN_LOOP_DATA __attribute__((section(".sdram")))
#else
#define MAIN_LOOP_DATA
#endif

#define FILE_MAX (JIM_PRIVILEGE_MAX * 80u)

static struct {
    struct {
        char id[JIM_PRIVILEGE_ID_MAX + 1u];
        uint32_t crc;
    } grant[JIM_PRIVILEGE_MAX];
    unsigned count;
    int dirty;   /* changed here: to be written */
    int changed; /* a grant came or went since jim_privilege_changed() was last asked */
    char text[FILE_MAX + 1u];
} pv MAIN_LOOP_DATA;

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
            if (n) {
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
        sum += pv.grant[i].crc + (uint32_t)pv.grant[i].id[0] * (i + 1u);
    }
    jim_privilege_parse(pv.text, n > 0 ? (uint32_t)n : 0u);
    uint32_t now = 0;
    for (unsigned i = 0; i < pv.count; i++) {
        now += pv.grant[i].crc + (uint32_t)pv.grant[i].id[0] * (i + 1u);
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
    return i >= 0 && pv.grant[i].crc == crc;
}

JIM_COLD int jim_privilege_granted_id(const char *id)
{
    return find(id) >= 0;
}

JIM_COLD int jim_os_module_grant(const char *id, uint32_t crc)
{
    if (!id || !id[0]) {
        return -1;
    }
    int i = find(id);
    if (i < 0) {
        if (pv.count >= JIM_PRIVILEGE_MAX) {
            jim_hal_log(JIM_LOG_WARN, "privilege", "too many grants: not kept");
            return -1;
        }
        i = (int)pv.count++;
        jim_str_copy(pv.grant[i].id, (int)sizeof pv.grant[i].id, id);
    } else if (pv.grant[i].crc == crc) {
        return 0;
    }
    pv.grant[i].crc = crc;
    pv.dirty = 1;
    pv.changed = 1;
    char line[96], n[12];
    jim_str_copy(line, sizeof line, "granted ");
    jim_str_append(line, sizeof line, id);
    jim_str_append(line, sizeof line, " (file ");
    jim_hex(n, crc, 8);
    jim_str_append(line, sizeof line, n);
    jim_str_append(line, sizeof line, ")");
    jim_hal_log(JIM_LOG_DEBUG, "privilege", line);
    return 0;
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
    const char *head = "# JimOS privileges (ADR 0019): <file CRC-32> <module id>, one a line\n";
    for (const char *p = head; *p && n + 1u < max; p++) {
        out[n++] = *p;
    }
    for (unsigned i = 0; i < pv.count; i++) {
        char hex[12];
        jim_hex(hex, pv.grant[i].crc, 8);
        for (unsigned k = 0; hex[k] && n + 1u < max; k++) {
            out[n++] = (char)(hex[k] >= 'A' && hex[k] <= 'F' ? hex[k] | 0x20 : hex[k]);
        }
        if (n + 1u < max) {
            out[n++] = ' ';
        }
        for (const char *p = pv.grant[i].id; *p && n + 1u < max; p++) {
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
