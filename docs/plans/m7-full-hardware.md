# M7: the whole hardware

**Status:** started 2026-12-03. The owner: "philosophically we want to make sure we're unlocking the full hardware for
JimOS here, that's the next milestone", and "we do want to move into stock's larger storage area".

SAFETY.md holds throughout: TE-BOOT must keep working (install, disk mode, format), the unit must always go back to
stock, and a write to a chip needs evidence (S4, S8) or, for the NAND, a proven driver and the owner's approval (S3).

## What JimOS uses today (survey, 2026-12-03)

| Part | JimOS | Stock | To unlock the rest |
|---|---|---|---|
| NAND | blocks 80-131: the store (E114-E117) | YAFFS2 at blocks 132-4095: user data, content, tape, album | **the hardest**: below |
| SDRAM 64 MB, L1 | all mapped (`op1.ld`) | the same; tape streamed to the NAND | nothing; a long tape needs the NAND |
| CPU | 400/80 MHz as stock; the main loop polls, never idles | unknown | IDLE between interrupts: processor only, measure battery drain first |
| Codec out | 44.1 kHz, headphones, speaker, volume | the same | done |
| Codec in | mic and line (E80, E81, E85), gain fixed at 0 dB | gains, threshold, "what you hear" | input gain and boost (codec registers: data sheet, S4); line-jack detect (pin unknown) |
| FM radio | unused; chip not identified | a source, 64-108 MHz | find the chip from TE-BOOT's function test in op1emu (reads); then a new chip's writes: the owner's approval |
| Accelerometer (0x53) | set up as stock and read (E79), unused | the G-force LFO, tombola | a HAL call and a modulator: no new hardware access |
| LEDs | VU meter (E84) | VU, battery, standby | polish |
| Display | the full 320x160 window | the same; brightness | brightness is panel SPI (S8): no evidence; not planned |
| USB | endpoint 0, a vendor interface (developer commands) | composite: MIDI, audio in/out, mass storage | MIDI then audio: the processor's own controller only |
| Power, gauge, RTC | read; the power manager as stock | the same, plus a learned battery max, a date | RTC setting: processor only, needs a UI |
| Keys, encoders, knob, switch, amp | all used | the same | done |

## Order (value against risk)

1. **The stock storage area** (YAFFS2), below: the biggest change for users (room for samples, the album, a long
   tape, the modules folder), and the riskiest.
2. **USB MIDI, then USB audio**: a composite device that keeps the developer interface. Low risk (no chip writes).
   MIDI done (E128: both ways, on the unit). USB audio and sync (Ableton Link through a utility module): planned in
   [usb-audio.md](usb-audio.md).
3. **The accelerometer** for modules (done, 2026-12-03: `JIM_FLAG_MOTION` and `config.motion`, ADR 0009's M7
   amendment; the simulator's `tilt`). The owner: expose it, don't build the module; the stock's G-force LFO can come
   later.
4. **Input gain** and the line jack's detection.
5. **Idle in the main loop** for battery life, measured with the gauge.
6. **The FM radio**: identify the chip first (emulator, reads), then the owner decides on its writes.

## The stock storage area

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

### What follows

- **JimOS's own format over that area is out.** TE's YAFFS2 scans all of 132-4095, so part of it can't be taken.
  Taking all of it risks TE-BOOT's mount at start, which is the one thing that must never break.
- **So JimOS writes YAFFS2 files that coexist with the stock's** (`/yaffs2/jimos/...`), checked against TE's own
  code: TE-BOOT's YAFFS2 runs in op1emu (E15's upload hook mounts it), so an emulated NAND JimOS wrote can be mounted
  by TE-BOOT and by the stock firmware before anything reaches the unit. Upstream YAFFS2 is GPL; JimOS's reader and
  writer are written from the on-NAND format, never from its code.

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

### Big files (next: an ADR first; proposed in ADR 0010, waiting for the owner)

The store's RAM copy (6 MB) caps what it holds; an album side or a long sample should live only in the stock area.
That changes the core's storage contract (`jim/hal.h`), so it needs an ADR first:
- **A big write can't be synchronous:** 20 MB at about 4 ms a page is 40 s of main loop. It has to finish later,
  the caller's buffer unchanged until then (the recorder's memory), with a way to ask whether it's done.
- **A big read must come in pieces** (`offset`, `max`), each a few pages, so a sampler loading 5 MB never stalls
  the audio (E116's stall net restarts after 2 s).
- **Reads by the core run at about 0.7 MB/s** (E126: a 2 KB page in 3 ms; the cycle counter wasn't the cause).
  The controller's page-read mode with DMA would be faster, but its DMA channel is the audio's (SPORT0), so a
  faster core loop or a channel swap is a question of its own.

The platform primitives exist (yaffs_write.c's step-wise create, yaffs_read.c's reads by offset).
