# Disk mode: the drive's files on a computer

**Status:** built and tested on the unit from RAM, 2026-12-06 (E159); in the next release (the owner: "disk mode it is! plan and execute"). M7's
([m7-full-hardware.md](m7-full-hardware.md)); the storage is JimOS's own YAFFS2 filesystem (ADR 0011).

## What the user sees

The OP-1 guide v2.2 (§13.5, p. 40): "your OP-1 will turn into a storage device. it will show up on your computer's
desktop when connected via USB". JimOS's way in is the storage page (shift + help, then storage), whose hint has said
"manage files in disk mode (coming)": **T3 there starts disk mode** (T3 is the guide's DISK key in COM mode; JimOS's
shift + COM is the recorders list, the owner's 2026-12-04 choice).

- The computer shows a disk named **JIMOS** (not "OP-1": that name is TE-BOOT's upload disk, and SAFETY.md S5's copy
  procedure looks for it) with the drive's files: `samples/`, `user/`, the album's sides, and so on.
- The screen shows the disk page: what has been read and written, how much room the computer may fill, and "eject on
  the computer, then press any mode key".
- **Eject** on the computer: JimOS applies the changes (a progress line), then leaves disk mode by itself and the
  sounds that changed reload. A mode key without an eject asks again first, then applies what it has.
- **A locked Mac ejects it at once** (E189): macOS mounts no removable disk while its screen is locked; unlock it
  first. The unit sees an eject with nothing read and leaves disk mode.
- While in disk mode the keys play nothing, nothing records, nothing is saved (the setup is saved first). The
  sound keeps playing what plays.

## How it works

The NAND holds YAFFS2, which no computer reads. Disk mode is a USB mass storage device (bulk-only transport, SCSI)
whose disk is **made up on the fly**: a FAT16 volume synthesized from the filesystem's files when disk mode starts.

- **Reads** of a file's clusters read the file (`jim_fs_read`). The boot sector, the FATs and the root directory are
  built in memory; a directory's clusters are generated when read.
- **Writes** never reach the NAND as sectors. The FATs and the root directory are memory. Any other cluster written
  goes to the **spool**: 1 MB segments, each written as a hidden file (`/.jimos-disk/NNNN`), and a map from cluster
  to its place in the spool. Reads see the spool first.
- **The commit** (at eject): the final FAT volume is parsed (the FAT, every directory from the root, long names) and
  compared with the snapshot. A file whose clusters are its old ones, untouched, and its size the same, is the same
  file: kept, or renamed if its name or folder changed (`jim_fs_rename`, one header). Every other file is written,
  read from the volume (spool and old files), into a staging folder; then everything is renamed into place; then what
  is gone is removed; then the spool. Old files are only read until the last phase, so any mix of moves, swaps and
  edits comes out right, and a power cut leaves each file old or new (the filesystem's own guarantee).
- **Room:** the computer is told the drive's free room halved (the spool, then the copy), less the reserve TE-BOOT
  needs. Clusters past that are marked bad in the FAT, so the computer never fills more than fits.
- **Not shown:** TE-BOOT's files (`/OP1_vdk.ldr`, `/samsung.dat`), the filesystem's temporary files and the spool.
  So the computer can't change them. The computer's own metadata (`._*`, `.DS_Store`, `.fseventsd`, `.Spotlight-V100`,
  `.Trashes`, `.TemporaryItems`, `System Volume Information`) is accepted and never written to the NAND.

### Why not a block device

The NAND is not a disk: pages are written once per erase, through YAFFS's tags and ECC, and SAFETY.md S3 lets only
JimOS's filesystem decide what goes where. Nothing the computer sends names a block or a page; it reaches the NAND
only as files, through the same calls `jimos push` uses, which refuse TE-BOOT's files and keep the reserve.

### USB

A second configuration of the same device (1209:0001): interface 0 stays the vendor interface (the developer
commands work in disk mode: `jimos log`, the restart request), interface 1 is mass storage (class 8, SCSI transparent,
bulk-only) on endpoint 2, bulk IN and OUT, 64-byte packets double-buffered in its 128-byte FIFO (ADSP-BF52x HRM
Table 26-1, p. 26-7). Entering and leaving disk mode reconnects (soft disconnect, then connect) so the computer reads
the new configuration. MIDI is off in disk mode, as stock's is. Full speed: about 1 MB/s at best; USB high speed
(usb-high-speed.md) would raise it later.

SCSI: INQUIRY, TEST UNIT READY, REQUEST SENSE, READ CAPACITY (10), READ FORMAT CAPACITIES, MODE SENSE (6, 10), READ
(10), WRITE (10), VERIFY (10), SYNCHRONIZE CACHE (10), PREVENT ALLOW MEDIUM REMOVAL, START STOP UNIT (eject). Anything
else: CHECK CONDITION, illegal request.

## Stages

1. **The filesystem's rename and mkdir** (`yaffs_fs.c`): a header rewritten, a file replaced removed after, power
   cuts tested at every flash operation. Done 2026-12-06 (`test_yaffs`, `test_rename`).
2. **The disk** (`platform/op1/src/disk.c`, portable, host-tested like the filesystem): the FAT16 volume, the spool,
   the commit; SCSI on top (`disk_scsi.c`). Tests: `test_disk` (a FAT16 writer of the test's own: new files and
   folders, a rename, a move, a swap, an edit in place, a delete, a folder renamed, the computer's metadata; the
   sectors back in four orders; the filesystem then holds exactly the volume's files, also after a remount); then
   **macOS's own FAT driver** (a script removed since, 2026-12-12: `test_disk` is the test kept): it attached the volume as a raw disk image (`hdiutil`, at a
   mount point in a temporary folder), `fsck_msdos` checks it, a user's session on it, detached and checked again, the
   changed sectors back shuffled; the commit leaves the filesystem holding exactly what macOS showed, and the next
   session's volume checks clean. Done 2026-12-06 (the disk; SCSI with stage 3). Found on the way: after a walk that
   opened files by their listed (decomposed) names, macOS's FAT driver can't find a non-ASCII name by its composed
   spelling, on a volume it made itself too; Finder passes listed names.
3. **USB mass storage** (`usb.c`: endpoint 2, the class requests, the bulk-only transport; `disk_scsi.c`) and
   `disk_mode.c` (USB served 10 ms of each pass; its memory `.disk`, 3 MB at 0x02900000); the core's disk page and
   the storage page's T3; the storage's own writes held while in disk mode. Done 2026-12-06.
4. **On the unit**, from RAM (E159): the Mac mounts JIMOS; every file read back identical to a backup; files copied
   in, renamed, deleted; ejected, saved with no errors, pulled back identical; TE-BOOT in op1emu over a drive with
   the renames (`scripts/emu-yaffs-write.sh`). Found: Spotlight indexed the volume (20 MB into the spool); the volume
   now shows `/.metadata_never_index` and `/.fseventsd/no_log`. Done 2026-12-06.
5. **A release** (S5) once the owner has used it.

## Later

- Faster: USB DMA for the FIFOs, high speed.
- The spool's second copy avoided where a new file is exactly a run of whole spool segments.
- A `modules` folder (M8) whose changes reload modules on eject.
