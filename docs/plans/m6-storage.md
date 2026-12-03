# M6: storage that survives a restart (the NAND)

**Status:** started 2026-12-03. Stage 1 done (the owner chose region A); stage 4 done: the read-only driver proved in
op1emu and on the unit (E112: the real chip's ID, block 4 byte for byte, region A erased with no bad blocks). The
software ECC (test_bch) and the write path (E113: in op1emu, only blocks 80-131 written, TE-BOOT's installer intact
over it) are done. Stage 3 (the snapshot store) is done in op1emu (E114) and wired into os_main behind JIM_NAND_STORE. Stage 5 done (E115: the
unit's first write, block 80 only, read back exact; TE-BOOT's blocks unchanged; TE-BOOT then installed SOUND13).
Stage 6: the store on the unit (E116: a preset kept across a restart; SOUND14 installed, a preset kept across a power
cycle). Stage 7: a backup and restore over USB (`jimos backup`, `jimos restore`; E117), since every firmware update
erases region A: back up before an update, restore after it.

**The owner's grant (2026-12-03, recorded here as SAFETY.md asks):** "I know that one has some safety concerns but I
grant you the exception to experiment with the aim to never brick TE-boot." This is the owner's approval S3 asks for,
for the experiments below. It does not loosen S1 (OTP) or S2 (TE-BOOT), and each stage still needs what S3 lists:
the driver passing its emulator suite, and a design that cannot reach blocks 0-3 or the bad-block markers. The
Platform lane's reading of it: experiment in op1emu freely; on the unit, reads first; the **first program or erase
on the unit's NAND waits for the owner to be awake** and to have seen the evidence, so a mistake can't run unattended.

## What M6 delivers

Presets (sounds), the sample library, album's recording and the settings kept across restarts, through the core's
storage API that already exists (`jim/store.h` over `jim_hal_store_*`, ADR 0009): today the simulator keeps files on
the host and the unit keeps them in RAM (`platform/op1/src/store_ram.c`). M6 replaces the unit's RAM store with one on
the NAND, behind the same HAL, so nothing above it changes.

## Stages

1. **Research and the safety review** (no device code): the chip, the BF524's NAND controller and ECC, the stock
   layout (TE-BOOT, the application, the stock filesystem), op1emu's NAND model. The region JimOS may use, and why it
   can't overlap TE-BOOT, the application's installer area or the bad-block markers.
2. **A driver in op1emu:** read ID, read page (with ECC), and, compiled only for the emulator at first, erase and
   program. Its suite: geometry, ECC round trips, bad blocks skipped, every address checked against the allowed
   region (a request outside it is refused before any command is sent), power cut mid-write in the emulator.
3. **The store on the driver** (a log-structured file store: whole-file writes, atomic replace, wear spread over the
   region), first in the emulator, then the simulator's host store stays as is.
4. **On the unit, read only:** the chip's ID and the region's blocks read and logged (erased or not, bad-block marks):
   the evidence for stage 5. SAFETY.md's `NAND_DRIVER_FILES` gains the driver, built read-only for the unit.
5. **On the unit, the first write:** with the owner awake. One erase and program of one block in the region, read
   back; then TE-BOOT's menu checked (COM), and a reinstall of the current package, to show goal B intact.
6. **The store on the unit,** then presets, samples, album and settings kept.

## Facts (stage 1, 2026-12-03; sources in each line)

- **The chip:** Micron MT29F4G08ABBDAH4 (1.8 V, x8): 2048 + 64 bytes a page, 64 pages a block (128 KiB), 4096
  blocks (512 MiB). Seen on a chip-off OP-1 board (local/sources/landscape-op1rescue: programmed.PNG, ID 0x2C 0xAC;
  the geometry from the programmer's database). op1emu models the 3.3 V sibling's ID (0x2C 0xDC) with the same
  geometry. ONFI commands: 00/30 read, 80/10 program, 60/D0 erase, 70 status, 90 ID, FF reset, EF/EE features.
- **Its ECC:** the part has an **internal 4-bit ECC** switched on with SET FEATURES (Micron's listing for
  MT29F4G08ABBDAH4:D); its minimum required ECC is in the datasheet's Error Management section, not in the repo.
  Block 0 needs only 1-bit ECC under 1000 erase cycles. NOP, timings, endurance: to read from the datasheet.
- **The BF524's NAND controller** (HRM ch. 20; 0xFFC03700): commands and addresses through the core, page data by
  DMA only (sharing DMA0 with the PPI, the display's video, unless remapped: TE-BOOT leaves it on channel 3), a
  Hamming ECC per 256 bytes (corrects 1 bit), the spare bytes moved by the core.
- **The stock layout:**
  - blocks 0-3: TE-BOOT (the boot ROM reads blocks 0-1; byte 63 of pages 0-1 the bad-block mark; ECC per 256
    bytes in 8-byte spare sections; HRM ch. 17 pp. 17-91..17-101; E6, E15);
  - blocks 4-131: the application area, which TE-BOOT's installer erases at every install (16 MiB) and writes
    from block 4 (the stock image fills 4-20, JimOS about 4-6);
  - from block 132: the stock firmware's **YAFFS2** filesystem (`/yaffs2`: the user's tapes and patches, its
    content, and per-unit files such as `cmel_gamma.dat`), to the chip's end; its spare layout and data ECC
    unknown; bad blocks retired YAFFS-style (one unit had 284).
  - TE-BOOT and the stock application both refuse to write their boot blocks while a write lock is set.
- **op1emu** models the chip and the controller (program only clears bits, erase sets a block and its spare to
  0xFF, ECC on DMA) but not timing, failures, bit errors, bad blocks or the NOP limit: it can prove a driver's
  command sequences, addresses and ECC layout, not its handling of a failing chip.

## Safety review (stage 1)

**Where JimOS may write.** Three candidates:

| Region | Survives a restart | Survives an install | Risk |
|---|---|---|---|
| **A. The application area above the image** (blocks 80-131, 6.5 MiB: the image may grow to 8 MiB, blocks 4-67, plus room for the installer's retries) | yes | **no**: TE-BOOT's installer erases blocks 4-131 | Lowest: TE-BOOT already erases and rewrites these blocks at every install, so nothing there is TE-BOOT's or the stock's. Far from blocks 0-3. Lost at every update, so needs a backup (USB disk mode, later). |
| B. Inside the stock YAFFS2, as YAFFS2 files (`/yaffs2/jimos/...`) | yes | yes | High: a writer compatible with TE's YAFFS2 (spare layout and ECC unknown); a mistake corrupts the user's stock data and per-unit files. |
| C. Raw blocks at the end of the chip | yes | yes | Unacceptable: those blocks are YAFFS2's; it would corrupt the stock filesystem and the unit's own files. |

**Proposal: A first.** It can't reach TE-BOOT (blocks 0-3) by construction: the driver refuses any block outside
80-131 before sending a command, and the check is a test in its suite. Its blocks are ones TE-BOOT's own installer
erases, so even a driver bug there is undone by the next install. The cost: the store is wiped by every firmware
update, so update means "export first" until something better exists. B can follow once A has run for weeks, with
YAFFS2's layout read (not guessed) from a unit's dump.

**The other hazards and their answers:**
- **Bad blocks:** never erase a block whose pages 0-1 have a mark (byte 0 and byte 63 of the spare, Micron's and the
  boot ROM's); keep marks when retiring a block; the region's blocks are read and listed before any write (stage 4).
- **ECC:** the controller's 1-bit Hamming is below what this chip needs for data that must last; use the chip's
  internal 4-bit ECC for JimOS's blocks if the datasheet allows switching it per operation, or a software BCH. Open:
  whether the internal ECC, left on, changes what TE-BOOT or the boot ROM read (the feature resets at power-off;
  a watchdog restart doesn't power off). Until that is known, JimOS **does not switch the internal ECC on**.
- **DMA:** use the NAND's own DMA channel as TE-BOOT leaves it (3), never the PPI's.
- **Power cut mid-write:** the store writes a new copy and then its index (log-structured), so a cut leaves the old
  file; tested in op1emu by stopping mid-program.
- **Wear:** the store spreads writes over its blocks; presets and settings are small; album recordings are written
  once.

## Open questions for the owner

1. **Region A** (lost at every firmware update; a backup over USB later), or wait for B (inside the stock YAFFS2,
   kept across updates, much more work and risk)?
2. **The Micron datasheet** (MT29F4G08ABBDA): the ECC requirement, NOP and the internal ECC's details decide the
   ECC design. Is it acceptable to fetch Micron's public datasheet into `local/datasheets/`?

## The owner's answers (2026-12-03)

1. **Region A** to start.
2. The datasheet: given (`local/datasheets/adi/MT29F4G08ABBDAH4.PDF`). Read: the minimum required ECC is 4 bits per
   528 bytes (Error Management, Table 21), so the controller's 1-bit Hamming is not enough for JimOS's data: a
   software 4-bit code (BCH) in the main loop. Partial programs: 4 a page. The factory bad-block mark: the first spare
   byte (2048) of a bad block's first page, 00h. Features (the internal ECC, OTP mode) survive RESET until power-off
   (p. 49): never set (SAFETY.md S3). READ ID byte 4 bit 7 shows the internal ECC's state without asking.
3. "Super super sure before doing anything that might compromise TE-BOOT's ability to flash things."

## Stage 3, proposed: the store as snapshots of the RAM store

The simplest design that can't lose data on a power cut. The unit already keeps its files in a RAM store
(`store_ram.c`, behind `jim_hal_store_*`); M6 keeps that as the working copy and saves **snapshots** of it to the
NAND:
- the region (52 blocks, 6.5 MiB) is two areas of 26 blocks (3.25 MiB) each; a snapshot goes to the area not holding
  the newest one: erase, then the file table and the files, page by page in the main loop's spare time, each 512
  bytes with its BCH parity, then **last** a header page (magic, sequence number, sizes, CRC). A snapshot without its
  header is ignored, so a power cut mid-save leaves the previous one;
- at start, the newest valid snapshot (highest sequence, header and CRC good) loads into the RAM store;
- a save starts a few seconds after the last change (a preset saved, a sample recorded); a change during a save
  abandons it (no header) and starts again;
- wear: each save cycles one area's blocks once; SLC endures far more saves than the store will see.

The cost: the store holds at most 3.25 MiB (presets and samples fit; album's recording would mostly not: it would
need its own area or B later). **The owner chose this** (2026-12-03). Built: E114.

Then stage 5, with the owner awake: the first write on the unit (one erase and program of block 80, read back), then
TE-BOOT's menu checked with COM and a package reinstalled, to show goal B intact; then the store on the unit.
