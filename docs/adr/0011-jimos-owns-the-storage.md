# ADR 0011: JimOS owns the storage

**Status:** accepted 2026-12-04. Supersedes the storage parts of ADR 0009's M6/M7 amendments and ADR 0010.

## Context

The owner (2026-12-04): JimOS is a first-party OS. It doesn't accommodate going back to anything else, and it
doesn't compete with the firmware that came before it: *"this is storage, we should just treat it like storage"*. The
one fixed point is TE-BOOT: it is never touched, and holding COM at power-on always reaches it and lets it install
firmware.

M6 and M7 built storage defensively, around another firmware that might come back: an ownership mark on every page,
erasing only blocks JimOS wrote, skipping other files' data when indexing, a fingerprint deciding between a fast and a
full mount, every small file inside one RAM snapshot, big files as a special case, a retired first region. Each piece
was careful; together they make a driver full of special cases.

## Decision

**One filesystem, JimOS's.** The NAND's blocks 132-4095 hold one YAFFS2 filesystem, and JimOS treats every file in
it as its own: listed, read, written, removed. Files that were there before JimOS are files. Nothing in JimOS names
another firmware.

**Why YAFFS2, in this layout:** TE-BOOT mounts this filesystem at every COM start and its installer writes the
firmware file into it (E120, E121). So the format is TE-BOOT's constraint: pages are well-formed YAFFS2 in the tags,
tags-ECC and Hamming layout TE-BOOT reads (E119, E124).

**What stays fixed for TE-BOOT** (SAFETY.md S3):
- blocks 0-131 are never programmed or erased by JimOS (TE-BOOT's own, and the application area its installer
  manages);
- every page JimOS writes is well-formed;
- the files TE-BOOT uses are never removed or rewritten: `/OP1_vdk.ldr` (its installer's copy of the firmware) and
  `/samsung.dat` (opened at every COM start);
- a reserve of free blocks always stays, so TE-BOOT's installer finds room;
- bad blocks are never erased or programmed.

**The driver** (`platform/op1`), plainly:
- **Mount:** read every block once: its summary page (63) where it has one, else its pages' tags. Build the object
  table (id, type, parent, name, size, header place) and, per file, a compact chunk map (a page address per chunk).
  Every block JimOS writes gets a summary; garbage collection rewrites blocks that lack one, so mounts get faster as
  the drive is used. TE-BOOT's checkpoint is dropped before JimOS's first write (as since E121).
- **Files are files.** Presets, samples, the setup, recordings: each its own file at its own path. No snapshot.
- **Writes** go through a queue: the call copies the data and returns; the driver programs a page per main-loop pass.
  A whole-file write is atomic (written under a temporary name, then renamed over the old; a temporary name found at
  mount is removed). A file written while it grows (a recording) streams.
- **Garbage collection:** any block whose chunks are all dead may be erased; the block with the fewest live chunks is
  collected first, a page a pass, in the background.
- **Main-loop budget:** at most one NAND operation (a page read or program, or an erase) a pass in the background.
- **USB:** list, read, write and remove files, so the computer can back up and restore any of it.

**The interface** (`core/hal/include/jim/hal.h`), what the core and the simulator build against:

```c
/* Storage: one filesystem, paths from its root, '/'-separated, no leading slash ("samples/kick.wav"; "" the root). */
int jim_hal_store_list(const char *dir, uint32_t index, char *name, uint32_t name_max, uint32_t *bytes, int *is_dir);
int32_t jim_hal_store_read(const char *path, uint32_t offset, void *buf, uint32_t max); /* -1 none, -2 not ready */
int jim_hal_store_write(const char *path, const void *head, uint32_t head_bytes, const void *body,
                        uint32_t body_bytes); /* atomic; queued; 0, or -1 (no room, or a protected file) */
int jim_hal_store_remove(const char *path);  /* a file, or an empty directory; -1 none or protected */
int jim_hal_store_protected(const char *path); /* 1: the system needs it (TE-BOOT's files): never removed */
/* streaming (a file written while it grows) as before: jim_hal_store_stream_begin / _stream / _stream_end */
typedef struct jim_storage_info {
    uint32_t total_bytes, free_bytes, bad_bytes, reserve_bytes; /* reserve: kept free, part of free */
    int ready;     /* the drive is mounted */
    int simulated; /* the simulator's directory */
} jim_storage_info;
int jim_hal_storage_info(jim_storage_info *out); /* 0, or -1: no storage */
```

What the space holds is the core's to work out by walking the files (the storage page: kinds by what files are, a
browser by folder), not the platform's.

## Consequences

- SAFETY.md's goal B becomes "TE-BOOT always works"; S3 is rewritten around the rules above, with its guards checked
  by the driver and proved in op1emu (TE-BOOT mounts after JimOS's writes, installs, and boots JimOS).
- Removed: the page mark, the ownership guards, the fast/full mount fingerprint, `skip_te_data`, the RAM snapshot
  store, region A (blocks 80-131) and its code, the special big-file path, and experiment images built for them.
- Our own file formats keep one current version, no readers for older ones (nothing on a unit is precious yet).
- The sample library reads audio files where they are on the drive; nothing is imported.
