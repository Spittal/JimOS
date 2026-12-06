/* Disk mode on the unit (docs/plans/disk-mode.md): the core asks (jim_hal_disk_mode), the storage's own writes are
 * held, the disk is made from the filesystem (disk.c) and the USB device comes back as mass storage (usb.c, SCSI by
 * disk_scsi.c); each main-loop pass then serves USB in a tight loop for most of the pass. At the computer's eject, or
 * when the core leaves: the device goes back to its usual configuration first (the computer can't write meanwhile),
 * then the commit, a step at a time, then the storage's writes again. */
#include "disk_mode.h"

#include "disk.h"
#include "disk_scsi.h"
#include "store_nand.h"

#include "jim/hal.h"
#include "jim/module.h"
#include "jim/platform/op1_cycles.h"
#include "jim/platform/op1_usb.h"
#include "jim/gfx.h"

#define DISK_MEM (3u << 20)
#define SERVE_MS 10u  /* of each pass: USB and the spool (the pass's own work, the screen, take the rest) */
#define COMMIT_MS 12u /* of each pass while saving */

/* op1.ld's .disk: 3 MB at 0x02900000, between the RAM run's staging (1 MB at 0x02800000) and its loader */
static uint8_t disk_mem[DISK_MEM] __attribute__((section(".disk"), aligned(32)));
static jim_disk disk __attribute__((section(".sdram")));
static jim_scsi scsi __attribute__((section(".sdram")));
static int state = JIM_DISK_MODE_OFF;
static uint32_t started_ms, saved_errors, saving_ms;

JIM_COLD static int op_command(void *ctx, const uint8_t *cdb, uint32_t cdb_len, uint32_t host_bytes)
{
    return jim_scsi_command(ctx, cdb, cdb_len, host_bytes);
}

JIM_COLD static int32_t op_in(void *ctx, uint8_t *out, uint32_t max)
{
    return jim_scsi_in(ctx, out, max);
}

JIM_COLD static int op_out(void *ctx, const uint8_t *in, uint32_t n)
{
    return jim_scsi_out(ctx, in, n);
}

JIM_COLD static int op_status(void *ctx)
{
    return jim_scsi_status(ctx);
}

static const jim_op1_usb_disk_ops ops = { op_command, op_in, op_out, op_status, &scsi };

JIM_COLD static void line(const char *a, uint32_t v, const char *b, uint32_t w, const char *c)
{
    char s[96], n[12];
    jim_str_copy(s, sizeof s, a);
    jim_decimal(n, (int32_t)v);
    jim_str_append(s, sizeof s, n);
    jim_str_append(s, sizeof s, b);
    jim_decimal(n, (int32_t)w);
    jim_str_append(s, sizeof s, n);
    jim_str_append(s, sizeof s, c);
    jim_hal_log(JIM_LOG_INFO, "disk", s);
}

JIM_COLD int jim_hal_disk_mode(int on)
{
    jim_fs *fs = jim_op1_store_fs();
    if (on) {
        if (state != JIM_DISK_MODE_OFF && state != JIM_DISK_MODE_FAILED) {
            return 0;
        }
        if (fs->state != JIM_FS_READY || fs->stream) {
            return -1; /* not mounted yet, or a file being written as it grows (the album) */
        }
        jim_op1_store_freeze(1);
        state = JIM_DISK_MODE_STARTING;
        return 0;
    }
    if (state == JIM_DISK_MODE_FAILED) {
        state = JIM_DISK_MODE_OFF;
    } else if (state == JIM_DISK_MODE_STARTING) {
        jim_op1_store_freeze(0);
        state = JIM_DISK_MODE_OFF;
    } else if (state == JIM_DISK_MODE_ON) {
        jim_op1_usb_disk(0); /* the computer gone first: nothing more is written while the changes are applied */
        state = JIM_DISK_MODE_SAVING;
        saving_ms = 0;
        jim_hal_log(JIM_LOG_INFO, "disk", scsi.ejected ? "ejected: saving" : "left without an eject: saving");
    }
    return 0;
}

JIM_COLD void jim_hal_disk_info(jim_disk_info *out)
{
    out->state = state;
    out->connected = state == JIM_DISK_MODE_ON && jim_op1_usb_disk_ready();
    out->ejected = scsi.ejected;
    out->read_kb = (uint32_t)(disk.stats.read_bytes >> 10);
    out->written_kb = (uint32_t)(disk.stats.written_bytes >> 10);
    out->room_kb = disk.stats.room_bytes >> 10;
    out->done = disk.stats.done;
    out->todo = disk.stats.todo;
    out->errors = state == JIM_DISK_MODE_OFF ? saved_errors : disk.stats.errors;
}

JIM_COLD void jim_op1_disk_service(uint32_t now_ms)
{
    jim_fs *fs = jim_op1_store_fs();
    const uint32_t t0 = jim_op1_cycles();
    switch (state) {
    case JIM_DISK_MODE_STARTING:
        while (!jim_fs_idle(fs) && jim_op1_cycles() - t0 < SERVE_MS * JIM_OP1_CYCLES_PER_MS) {
            jim_op1_store_tick(); /* what was queued before: written first, so the disk shows it */
        }
        if (!jim_fs_idle(fs)) {
            return;
        }
        if (jim_disk_begin(&disk, fs, disk_mem, sizeof disk_mem)) {
            jim_hal_log(JIM_LOG_WARN, "disk", "can't start: too many files, or too little memory");
            jim_op1_store_freeze(0);
            state = JIM_DISK_MODE_FAILED;
            return;
        }
        jim_scsi_init(&scsi, &disk);
        jim_op1_usb_disk(&ops);
        started_ms = now_ms;
        state = JIM_DISK_MODE_ON;
        line("on: files and folders ", disk.count - 1u, ", room KB ", disk.stats.room_bytes >> 10, "");
        line("volume: sectors ", disk.sectors, ", cluster bytes ", disk.cluster_bytes, "");
        line("start: ms ", jim_op1_cycles() / JIM_OP1_CYCLES_PER_MS - t0 / JIM_OP1_CYCLES_PER_MS, "", 0, "");
        return;
    case JIM_DISK_MODE_ON: {
        while (jim_op1_cycles() - t0 < SERVE_MS * JIM_OP1_CYCLES_PER_MS) {
            jim_op1_usb_poll();
            if (!jim_fs_idle(fs)) {
                jim_op1_store_tick(); /* the spool's segments to the NAND */
            }
            if (scsi.ejected) {
                (void)jim_hal_disk_mode(0);
                return;
            }
        }
        static uint32_t said;
        if (now_ms - said >= 10000u) {
            said = now_ms;
            line("serving: commands ", jim_op1_usb_disk_count(), ", read KB ", (uint32_t)(disk.stats.read_bytes >> 10),
                 "");
            line("written KB ", (uint32_t)(disk.stats.written_bytes >> 10), ", spool KB ", disk.stats.spool_bytes >> 10,
                 "");
        }
        return;
    }
    case JIM_DISK_MODE_SAVING: {
        int r = 1;
        while (r == 1 && jim_op1_cycles() - t0 < COMMIT_MS * JIM_OP1_CYCLES_PER_MS) {
            r = jim_disk_commit_step(&disk);
            jim_op1_store_tick();
        }
        saving_ms += (jim_op1_cycles() - t0) / JIM_OP1_CYCLES_PER_MS;
        if (r == 1) {
            return;
        }
        line("saved: written ", disk.stats.written, ", renamed ", disk.stats.renamed, "");
        line("saved: removed ", disk.stats.removed, ", folders made ", disk.stats.made, "");
        line("saved: errors ", disk.stats.errors, ", saving took ms ", saving_ms, "");
        line("session: ms ", now_ms - started_ms, ", spool KB ", disk.stats.spool_bytes >> 10, "");
        saved_errors = disk.stats.errors + (r < 0);
        jim_op1_store_freeze(0);
        state = JIM_DISK_MODE_OFF;
        return;
    }
    default:
        return;
    }
}

JIM_COLD int jim_op1_disk_active(void)
{
    return state != JIM_DISK_MODE_OFF && state != JIM_DISK_MODE_FAILED;
}
