# M7: the whole hardware

> **Moved (2026-12-09; ADR 0020, section 3).** `JIM_FLAG_MOTION` below is the capability `motion` now: a module
> declares it in `module.json` and reads `config->motion` (docs/modules.md, "The services").

**Status:** started 2026-12-03; under way (2026-12-05): the storage (ADR 0011, E134-E136), USB MIDI, the accelerometer
for modules and input gain done; disk mode built (E159, [disk-mode.md](disk-mode.md)); USB audio, idle and the FM radio open; the jacks detected (E198). The owner: "philosophically we want to make sure we're unlocking the full hardware for
JimOS here, that's the next milestone", and "we do want to move into stock's larger storage area".

SAFETY.md holds throughout: TE-BOOT must keep working (install, disk mode, format), the unit must always go back to
stock, and a write to a chip needs evidence (S4, S8) or, for the NAND, a proven driver and the owner's approval (S3).

## What JimOS uses today (survey, 2026-12-03; updated 2026-12-05)

| Part | JimOS | Stock | To unlock the rest |
|---|---|---|---|
| NAND | blocks 132-4095: one YAFFS2 filesystem JimOS owns, real files (ADR 0011, E134-E136) | YAFFS2 at blocks 132-4095: user data, content, tape, album | done; disk mode (the files on a computer over USB) open |
| SDRAM 64 MB, L1 | all mapped (`op1.ld`) | the same; tape streamed to the NAND | nothing; a long tape needs the NAND |
| CPU | 400/80 MHz as stock; the main loop polls, never idles | unknown | IDLE between interrupts: processor only, measure battery drain first |
| Codec out | 44.1 kHz, headphones, speaker, volume | the same | done |
| Codec in | mic and line (E80, E81, E85); input gain from the samplers' sampling page (E130) | gains, threshold, "what you hear" | input gain and boost (codec registers: data sheet, S4); the jacks detected (E198: expander 0x27 GP6 in, GP7 out), not yet acted on |
| FM radio | unused; chip not identified | a source, 64-108 MHz | find the chip from TE-BOOT's function test in op1emu (reads); then a new chip's writes: the owner's approval |
| Accelerometer (0x53) | set up as stock and read (E79); modules read it (`JIM_FLAG_MOTION`) | the G-force LFO, tombola | a HAL call and a modulator: no new hardware access |
| LEDs | VU meter (E84) | VU, battery, standby | polish |
| Display | the full 320x160 window | the same; brightness | brightness is panel SPI (S8): no evidence; not planned |
| USB | endpoint 0, a vendor interface (developer commands); MIDI on endpoint 1 (E128) | composite: MIDI, audio in/out, mass storage | MIDI then audio: the processor's own controller only |
| Power, gauge, RTC | read; the power manager as stock | the same, plus a learned battery max, a date | RTC setting: processor only, needs a UI |
| Keys, encoders, knob, switch, amp | all used | the same | done |

## Order (value against risk)

1. **The stock storage area** (YAFFS2), below (done: ADR 0011, E134-E136; disk mode open): the biggest change for users (room for samples, the album, a long
   tape, the modules folder), and the riskiest.
2. **USB MIDI, then USB audio**: a composite device that keeps the developer interface. Low risk (no chip writes).
   MIDI done (E128: both ways, on the unit). USB audio and sync (Ableton Link through a utility module): planned in
   [usb-audio.md](usb-audio.md). USB high speed, a screen stream and video recording: [usb-high-speed.md](usb-high-speed.md).
3. **The accelerometer** for modules (done, 2026-12-03: `JIM_FLAG_MOTION` and `config.motion`, ADR 0009's M7
   amendment; the simulator's `tilt`). The owner: expose it, don't build the module; the stock's G-force LFO can come
   later.
4. **Input gain** (done: the samplers' sampling page sets it, E130) and the jacks' detection (E198: read and logged; nothing acts on it yet).
5. **Idle in the main loop** for battery life: done (E203, E207). On battery the core idles 70-78% of the time and
   the unit draws 73.5 mA against 78.6 (6.4% less; the gauge restarted with the stock's control value, the owner's
   approval). More would need the clock or voltage lowered while idle: PLL_CTL and VR_CTL, not planned.
6. **The FM radio**: identify the chip first (emulator, reads), then the owner decides on its writes.

## The storage area

### Facts (2026-12-03)

- **TE-BOOT mounts the YAFFS2 at every start.** Its panel choice (`0xF4E6`-`0xF5AE`, E24) calls `0x1d2e` at
  `0xf578`, which mounts YAFFS2 (`0x1af2`), opens `/yaffs2/samsung.dat` (string at `0xff804a58`), then unmounts
  (`0x1bda`). Verified in `local/firmware-analysis/disasm_boot_sdram.txt`. The mount's errors print from
  `fs_front.c:250-276` after interrupts are disabled (`0xffa05a22`); whether it then halts is not yet read.
  **So a YAFFS2 that TE-BOOT can't mount could cost its menu: install and format.** The normal boot (COM not held)
  does not mount it: the boot ROM goes to block 4 (E6).
- TE-BOOT's upload writes every package member to `/yaffs2/<name>` and keeps `OP1_vdk.ldr` there (E15); "Factory
  reset" deletes `/yaffs2/user`; "Format drive" erases blocks 132-4095.
- The stock firmware keeps user data in `/yaffs2/user/` (`op1.db`, `tape.db`, tape audio, album sides, synth and
  drum presets) and factory content in `/yaffs2/content/` (reinstalled by `op1_246.op1`). No keys or serials there.
- **TE-BOOT writes a YAFFS2 checkpoint at every start with COM held** (E118, op1emu): 32 pages in the first free
  block, tagged sequence 0x21. Its menu came up over an erased, a valid and a damaged area alike. So a JimOS writer
  must invalidate the checkpoint before writing, and find it by its tags.
- The on-NAND format (spare layout, tags, ECC, checkpoints, block summaries) is **not known from a unit**: op1emu
  assumes 28-byte tags at spare offset 4, which the stock firmware accepts in the emulator. TE-BOOT's strings show a
  recent YAFFS2 (checkpoints, block summaries, inband tags) and TE's own flash layer (`te_yflash2.c`).

### Now (ADR 0011, E134)

JimOS owns blocks 132-4095 as one YAFFS2 filesystem; every file in it is JimOS's. Stages 1-5 below (E118-E127) were
built around coexisting with the stock firmware; their code is gone (the page mark, ownership guards, the fast-mount
fingerprint, the RAM snapshot store, region A). What stays: the format, written from E119-E121, and TE-BOOT as the one
constraint (SAFETY.md S3).
- `platform/op1/src/yaffs_fs.c`: the filesystem (an object table, a 3-byte page address per chunk, 1.5 MB); mounts
  newest block first in main-loop steps; writes through a queue a page a pass (temporary name, then a rename: atomic;
  read-your-writes); streams; background garbage collection, any block, fewest live pages first.
- `nand_write.c`: blocks 132-4095 only, never a bad block, well-formed pages only, a page only when erased.
- Files over USB: `jimos ls / pull / push / rm / backup / restore`.
- The mount read 1.3-2.8 MB on the unit by the core (2.9-5.2 s, E135). Pages are now read by the controller's page
  mode through DMA2 with its hardware ECC (E136): 7.8 MB/s on the unit against the core's 2.2, every page the same.

Stages 1-5, as they were (history):

### Stages

1. **Emulator, TE-BOOT's mount** (no unit): done for three areas (E118: the menu over all; a checkpoint written at
   each start). Still to read: the end of `0xffa05a22` (does a failed mount halt) and the format's bad-block
   handling.
2. **Read the unit's area** (done, E119: the spare layout, the data's Hamming ECC, 268 retired blocks, the checkpoint
   and block summaries; next, as needed: the object headers, to list the stock's files) with the read-only driver (`nand_read.c`, S3's read rules): the spare bytes of every page
   of blocks 132-4095 and some pages' data, to learn the real layout, ECC, sequence numbers, checkpoints, summaries
   and retired blocks. The data is the owner's (tapes, albums): kept in `local/`, never committed.
3. **A reader** in JimOS (done, E120: `yaffs_read.c`; on the unit it reads TE-BOOT's copy of SOUND15 byte for byte;
   mounting takes 4.9 s in main-loop steps). List and read the stock's files (samples from the stock's tape and
   album are a first use).
4. **A writer** (done in op1emu, E121: `yaffs_write.c`; TE-BOOT opens a file JimOS wrote, honours its removal,
   garbage-collects around it, installs over it, and starts after a power cut at any point) for `/yaffs2/jimos/`,
   proven in op1emu: TE-BOOT mounts it, the stock firmware runs over it, a power
   cut mid-write leaves a mountable filesystem, TE-BOOT's installer and format still work.
5. **The owner's approval**, then the unit (done, E122-E123: the guarded driver; on the unit a file written under
   `/jimos`, kept by TE-BOOT through a COM-held start, read back and removed; nothing else touched but TE's
   checkpoint). The store moved there (E126, SOUND16: it outlives firmware updates). The mount takes 0.3 s at
   start, the fast way (E127), and a full mount only after TE-BOOT has written.

### Reading speed

Reads by the core run at about 0.7 MB/s (E126: a 2 KB page in 3 ms), which is what the mount and a big sample's load
cost. The controller's page-read mode with DMA would be faster (and computes the Hamming ECC itself, HRM 20-8), but
its DMA channel is the audio's (SPORT0), so a faster core loop or a channel swap is a question of its own. (Answered
in E136: the page mode through DMA2, 7.8 MB/s on the unit.)
