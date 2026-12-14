/*
 * Disk mode's SCSI commands (docs/further-reading/plans/disk-mode.md): what a computer's mass storage driver sends over bulk-only
 * transport (usb.c carries them), answered from the disk (disk.h). Portable C, tested on the host. The command set a
 * removable direct-access device needs (SPC-2, SBC-2): INQUIRY, TEST UNIT READY, REQUEST SENSE, READ CAPACITY (10),
 * READ FORMAT CAPACITIES, MODE SENSE (6, 10), READ (10), WRITE (10), VERIFY (10), SYNCHRONIZE CACHE (10), PREVENT
 * ALLOW MEDIUM REMOVAL, START STOP UNIT (an eject ends the session: the medium is gone from then). Anything else:
 * CHECK CONDITION, ILLEGAL REQUEST.
 */
#ifndef JIM_OP1_DISK_SCSI_H
#define JIM_OP1_DISK_SCSI_H

#include <stdint.h>

#include "disk.h"

enum { JIM_SCSI_NONE, JIM_SCSI_IN, JIM_SCSI_OUT }; /* a command's data phase */

typedef struct {
    jim_disk *disk;
    uint8_t key, asc, ascq; /* the sense REQUEST SENSE reports, then clears */
    uint8_t ejected, prevent, failed;
    uint8_t reply[36];
    uint32_t reply_n, reply_at;
    uint32_t lba, sectors; /* READ, WRITE: what is left */
    uint32_t commands;
} jim_scsi;

void jim_scsi_init(jim_scsi *s, jim_disk *disk);
/* A command block (the CBW's): its data phase (JIM_SCSI_*). `host_bytes` is what the host will move. */
int jim_scsi_command(jim_scsi *s, const uint8_t *cdb, uint32_t cdb_len, uint32_t host_bytes);
/* The data to the host: up to `max` bytes (whole sectors for READ: max a multiple of 512) into `out`: bytes, 0 when
 * there is no more (the transport pads what the host still expects), -1 failed (the sense says why). */
int32_t jim_scsi_in(jim_scsi *s, uint8_t *out, uint32_t max);
/* The data from the host, a sector at a time for WRITE (n = 512): 1 taken, 0 busy (call again after a filesystem
 * tick), -1 failed (the rest of the command's data is dropped). */
int jim_scsi_out(jim_scsi *s, const uint8_t *in, uint32_t n);
/* The command's status: 0 good, 1 check condition. */
int jim_scsi_status(const jim_scsi *s);

#endif
