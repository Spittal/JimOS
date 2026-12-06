/* Disk mode's SCSI commands (disk_scsi.h). The command and data layouts: SPC-2 (INQUIRY, REQUEST SENSE's fixed
 * format, MODE SENSE's headers, the sense codes) and SBC-2 (READ CAPACITY (10), READ/WRITE (10), START STOP UNIT);
 * READ FORMAT CAPACITIES as the UFI specification has it (hosts ask removable media for it). Main loop only. */
#include "disk_scsi.h"

#include "jim/module.h"

#define KEY_NOT_READY 0x02u
#define KEY_MEDIUM 0x03u
#define KEY_ILLEGAL 0x05u

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v;
}

JIM_COLD static void sense(jim_scsi *s, uint8_t key, uint8_t asc, uint8_t ascq)
{
    s->key = key, s->asc = asc, s->ascq = ascq;
    s->failed = 1;
}

JIM_COLD static void reply(jim_scsi *s, const uint8_t *data, uint32_t n)
{
    for (uint32_t i = 0; i < n && i < sizeof s->reply; i++) {
        s->reply[i] = data[i];
    }
    s->reply_n = n < sizeof s->reply ? n : sizeof s->reply;
    s->reply_at = 0;
}

JIM_COLD void jim_scsi_init(jim_scsi *s, jim_disk *disk)
{
    uint8_t *p = (uint8_t *)s;
    for (uint32_t i = 0; i < sizeof *s; i++) {
        p[i] = 0;
    }
    s->disk = disk;
    /* (no unit attention at start: the host sees the medium as it first asks) */
}

JIM_COLD int jim_scsi_command(jim_scsi *s, const uint8_t *cdb, uint32_t cdb_len, uint32_t host_bytes)
{
    s->failed = 0;
    s->reply_n = s->reply_at = 0;
    s->sectors = 0;
    s->commands++;
    if (cdb_len < 6u) {
        sense(s, KEY_ILLEGAL, 0x20, 0);
        return JIM_SCSI_NONE;
    }
    const uint8_t op = cdb[0];
    const uint32_t capacity = jim_disk_sectors(s->disk);
    if (s->ejected && op != 0x03 && op != 0x12) { /* the medium is gone: only INQUIRY and REQUEST SENSE answer */
        sense(s, KEY_NOT_READY, 0x3A, 0);
        return op == 0x2A ? JIM_SCSI_OUT : (host_bytes ? JIM_SCSI_IN : JIM_SCSI_NONE);
    }
    switch (op) {
    case 0x00: /* TEST UNIT READY */
        return JIM_SCSI_NONE;
    case 0x03: { /* REQUEST SENSE: the fixed format, 18 bytes */
        uint8_t r[18] = { 0x70, 0, s->key, 0, 0, 0, 0, 10, 0, 0, 0, 0, s->asc, s->ascq, 0, 0, 0, 0 };
        if (s->ejected) {
            r[2] = KEY_NOT_READY, r[12] = 0x3A, r[13] = 0;
        }
        reply(s, r, sizeof r);
        s->key = s->asc = s->ascq = 0;
        return JIM_SCSI_IN;
    }
    case 0x12: { /* INQUIRY: a removable direct-access device; vital product data pages: none */
        if (cdb[1] & 1u) {
            sense(s, KEY_ILLEGAL, 0x24, 0);
            return JIM_SCSI_IN;
        }
        static const uint8_t r[36] = { 0x00, 0x80, 0x04, 0x02, 31, 0, 0, 0,
                                       'J', 'i', 'm', 'O', 'S', ' ', ' ', ' ',
                                       'O', 'P', '-', '1', ' ', 'd', 'i', 's', 'k', ' ', ' ', ' ', ' ', ' ', ' ', ' ',
                                       '0', '.', '1', ' ' };
        reply(s, r, sizeof r);
        return JIM_SCSI_IN;
    }
    case 0x1A:   /* MODE SENSE (6): the header only (no pages), not write protected */
    case 0x5A: { /* MODE SENSE (10) */
        static const uint8_t r6[4] = { 3, 0, 0, 0 }, r10[8] = { 0, 6, 0, 0, 0, 0, 0, 0 };
        if (op == 0x1A) {
            reply(s, r6, sizeof r6);
        } else {
            reply(s, r10, sizeof r10);
        }
        return JIM_SCSI_IN;
    }
    case 0x1B: /* START STOP UNIT: LoEj with Start clear is an eject */
        if ((cdb[4] & 0x02u) && !(cdb[4] & 0x01u)) {
            s->ejected = 1;
        }
        return JIM_SCSI_NONE;
    case 0x1E: /* PREVENT ALLOW MEDIUM REMOVAL: kept (the unit's keys can always leave) */
        s->prevent = cdb[4] & 1u;
        return JIM_SCSI_NONE;
    case 0x23: { /* READ FORMAT CAPACITIES: one formatted capacity */
        uint8_t r[12] = { 0, 0, 0, 8, 0, 0, 0, 0, 0x02, 0, 0x02, 0x00 };
        put_be32(r + 4, capacity);
        reply(s, r, sizeof r);
        return JIM_SCSI_IN;
    }
    case 0x25: { /* READ CAPACITY (10): the last block and the block's size */
        uint8_t r[8];
        put_be32(r, capacity - 1u);
        put_be32(r + 4, JIM_DISK_SECTOR);
        reply(s, r, sizeof r);
        return JIM_SCSI_IN;
    }
    case 0x28:   /* READ (10) */
    case 0x2A:   /* WRITE (10) */
    case 0x2F: { /* VERIFY (10): nothing to verify against; good */
        if (cdb_len < 10u) {
            sense(s, KEY_ILLEGAL, 0x20, 0);
            return op == 0x2A ? JIM_SCSI_OUT : JIM_SCSI_IN;
        }
        const uint32_t lba = be32(cdb + 2), n = (uint32_t)cdb[7] << 8 | cdb[8];
        if (op == 0x2F) {
            return JIM_SCSI_NONE;
        }
        if (lba > capacity || n > capacity - lba) {
            sense(s, KEY_ILLEGAL, 0x21, 0);
            return op == 0x2A ? JIM_SCSI_OUT : JIM_SCSI_IN;
        }
        s->lba = lba;
        s->sectors = n;
        return op == 0x2A ? JIM_SCSI_OUT : JIM_SCSI_IN;
    }
    case 0x35: /* SYNCHRONIZE CACHE (10): what was written is in the spool already */
        return JIM_SCSI_NONE;
    default:
        sense(s, KEY_ILLEGAL, 0x20, 0);
        return host_bytes ? JIM_SCSI_IN : JIM_SCSI_NONE;
    }
}

JIM_COLD int32_t jim_scsi_in(jim_scsi *s, uint8_t *out, uint32_t max)
{
    if (s->failed) {
        return 0;
    }
    if (s->sectors) { /* READ (10) */
        uint32_t n = max / JIM_DISK_SECTOR;
        if (n > s->sectors) {
            n = s->sectors;
        }
        if (!n) {
            return 0;
        }
        if (jim_disk_read(s->disk, s->lba, n, out)) {
            sense(s, KEY_MEDIUM, 0x11, 0); /* unrecovered read error */
            return -1;
        }
        s->lba += n;
        s->sectors -= n;
        return (int32_t)(n * JIM_DISK_SECTOR);
    }
    uint32_t n = 0;
    while (n < max && s->reply_at < s->reply_n) {
        out[n++] = s->reply[s->reply_at++];
    }
    return (int32_t)n;
}

JIM_COLD int jim_scsi_out(jim_scsi *s, const uint8_t *in, uint32_t n)
{
    if (s->failed || !s->sectors || n != JIM_DISK_SECTOR) {
        return -1;
    }
    const int32_t r = jim_disk_write(s->disk, s->lba, 1, in);
    if (r < 0) {
        sense(s, KEY_MEDIUM, 0x0C, 0); /* write error: the spool or the NAND full */
        return -1;
    }
    if (r == 0) {
        return 0;
    }
    s->lba++;
    s->sectors--;
    return 1;
}

JIM_COLD int jim_scsi_status(const jim_scsi *s)
{
    return s->failed ? 1 : 0;
}
