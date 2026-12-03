# M6: storage that survives a restart (the NAND)

**Status:** started 2026-12-03. Stage 1 (research and the safety review) in progress.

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

## Facts

(Stage 1: to fill from the research, each with its source.)

## Safety review

(Stage 1.)
