/*
 * Disk mode's disk (docs/further-reading/plans/disk-mode.md): the filesystem's files (yaffs_fs.h) as a FAT16 volume a computer mounts
 * over USB mass storage, made up when disk mode starts. Portable C, tested on the host like the filesystem.
 *
 * The volume: a boot sector, two FATs and the root directory in memory (as the computer last wrote them); then the
 * data clusters: each file's contiguous, each directory's generated when read (long names, numbered short names).
 * Clusters past the room the computer may fill are marked bad.
 *
 * Writes never reach the NAND as sectors (SAFETY.md S3): the memory part takes them in place; a data cluster written
 * goes to the spool, 1 MB segments each written as a hidden file (`/.jimos-disk/sNNNNN`), and a map from cluster to
 * spool slot. Reads see the spool first.
 *
 * The commit (at eject, jim_disk_commit_step until done): the volume parsed from its FAT and directories; a file whose
 * clusters, untouched, and size are the snapshot's is that file (kept, or renamed: one header); every other file is
 * written from the volume into the staging folder; then the moved files go to the staging folder, what is gone is
 * removed, directories are made, and everything is renamed into place; then the spool and the staging folder go. Old
 * files are read only before anything is changed, so any mix of moves, swaps and edits comes out right.
 *
 * Not shown: TE-BOOT's files, the filesystem's temporary files and anything named ".jimos*". The computer's own
 * metadata (._*, .DS_Store, .fseventsd, ...) is taken and never written to the NAND.
 */
#ifndef JIM_OP1_DISK_H
#define JIM_OP1_DISK_H

#include <stdint.h>

#include "yaffs_fs.h"

#define JIM_DISK_SECTOR 512u
#define JIM_DISK_OBJECTS 4096u      /* files and directories shown */
#define JIM_DISK_SEGMENT (1u << 20) /* the spool's segments */
#define JIM_DISK_PATH 1024u
#define JIM_DISK_NAMES (384u << 10)

/* What it takes to start (jim_disk_memory: the bytes `mem` needs for a filesystem of `total` bytes). */
uint32_t jim_disk_memory(uint32_t total);

typedef struct {
    uint32_t parent;          /* its directory's index (the root: 0, itself) */
    uint32_t name, shown;     /* its name in the filesystem, and on the disk (the names' pool) */
    uint32_t size;            /* a file's bytes */
    uint32_t first, clusters; /* its clusters: first .. first + clusters - 1 */
    uint32_t child, children; /* a directory's: objects child .. child + children - 1 */
    uint32_t slots;           /* a directory: its 32-byte entries; any other: its own (long name's and short) */
    uint8_t dir, longs;       /* longs: its long name's entries */
    uint8_t kept;             /* the commit: the volume still has it */
    uint8_t virt;             /* shown only (the computer's metadata files that keep it from indexing): not a file */
    char sfn[11];
} jim_disk_object;

/* An entry of the volume as the commit parsed it. */
typedef struct {
    uint32_t parent, name, size, first;
    int32_t match; /* the snapshot's object it is (a file untouched; a directory by its first cluster), or -1 */
    uint8_t dir, state;
    uint16_t pad;
} jim_disk_entry;

typedef struct {
    uint64_t read_bytes, written_bytes;
    uint32_t spool_bytes, room_bytes;    /* the spool's use; what the computer was given */
    uint32_t written, renamed, removed, made, kept, errors; /* the commit's */
    uint32_t phase, done, todo;          /* the commit's progress */
} jim_disk_stats;

enum { JIM_DISK_OFF, JIM_DISK_ON, JIM_DISK_COMMITTING, JIM_DISK_DONE, JIM_DISK_FAILED };

typedef struct {
    jim_fs *fs;
    int state;
    /* the volume */
    uint32_t sectors, spc, cluster_bytes, reserved, fat_sectors, root_entries, root_sectors, data_start, clusters;
    uint32_t used_clusters, free_clusters;
    uint8_t *meta; /* sectors 0 .. data_start - 1 */
    uint32_t *map; /* per cluster: its spool slot + 1, or 0 */
    jim_disk_object *objects;
    uint16_t *owners; /* the objects with clusters, in cluster order */
    uint32_t count, owners_n;
    char *names;
    uint32_t names_used;
    /* the spool */
    uint8_t *segment;
    uint32_t per_segment, open, fill, slots, slots_max;
    uint8_t *cluster; /* a cluster's worth: the commit's reads */
    /* the commit */
    jim_disk_entry *entries;
    uint32_t entries_n, *order; /* order: the entries' path hashes */
    uint32_t phase, at, sub, pos, len, chain, left;
    char path[JIM_DISK_PATH], path2[JIM_DISK_PATH];
    jim_disk_stats stats;
} jim_disk;

/* Starts: the snapshot of `fs` (mounted, its queue idle) and the volume, in `mem` (jim_disk_memory bytes). 0, or -1
 * (too little memory, too many files, the filesystem not ready). */
int jim_disk_begin(jim_disk *d, jim_fs *fs, void *mem, uint32_t mem_bytes);
uint32_t jim_disk_sectors(const jim_disk *d);
/* `count` sectors from `lba`: 0, or -1 (unreadable: a file's page failed its ECC). */
int jim_disk_read(jim_disk *d, uint32_t lba, uint32_t count, uint8_t *out);
/* `count` sectors to `lba`: the sectors taken (fewer: the spool is busy, call again after jim_fs_tick), or -1 (no
 * room: the spool is full, or the NAND). */
int32_t jim_disk_write(jim_disk *d, uint32_t lba, uint32_t count, const uint8_t *in);
/* The commit, a bounded step a call (the caller ticks the filesystem between): 1 more to do, 0 done, -1 failed. */
int jim_disk_commit_step(jim_disk *d);
/* 1 if `name` is the computer's metadata (._*, .DS_Store, ...): never shown, never kept. */
int jim_disk_metadata(const char *name);

#endif
