# platform/op1: the device

JimOS on the OP-1's ADSP-BF524: the drivers behind `jim/hal.h`, the main loop,
and the images built from them. The core (`core/`) reaches hardware only
through this directory.

## The guarded drivers (SAFETY.md)

| File | Rule | What it alone may touch |
|---|---|---|
| `twi.c` | S4 | The I²C controller. Writes only the triples in `twi_allowlist.def`, reads only those in `twi_reads.def`; anything else is refused. |
| `panel.c` | S8 | GPIO ports F, G and H, the SPI controller, the pin functions. Plays only the scripts in `panel_sequence.def` (TE-BOOT's own traffic, from a pin-level trace of it in op1emu; ADR 0021), and fails closed on a panel it can't identify. |
| `src/nand_read.c`, `src/nand_write.c` | S3 | The NAND controller. Blocks 0–131 are never programmed or erased; the storage area (132–4095) only as well-formed YAFFS2 pages. |
| `src/rtc.c` | S11 | The real-time clock: the date and time, set when the owner asks. |

`tools/check_safety.py` (in `scripts/check.sh`) enforces the boundaries. A change to how the panel or I²C start-up
is played is run first on the unit with the owner; a change to the NAND driver's checks needs the owner's approval
(S3, S8).

## The rest

- `op1.ld`, `src/crt0.S`, `src/mem.c`: the memory layout and start-up.
- `src/os_main.c`: start-up and the main loop; USB's developer commands (S5).
- `src/hal_op1.c`, `src/op1_display.c`, `src/audio_op1.c`, `src/codec.c`: `jim/hal.h` on the unit: the screen, the
  audio interrupt, the codec.
- `src/usb.c`, `src/ramrun.c`, `src/restart.c`: USB (the log, MIDI, audio, the screen stream, disk mode), an image
  run from RAM, the restart through the watchdog.
- `src/yaffs_fs.c`, `src/yaffs_format.c`, `src/store_nand.c`, `src/store_usb.c`, `src/disk*.c`: the storage
  (ADR 0011): the filesystem, its files over USB, disk mode.
- `src/isolate.c`, `src/isolate_entry.S`, `src/isolate_ops.c`, `src/cache.c`: isolated modules in user mode (S10,
  ADR 0019), the caches and the CPLB tables.
- `src/crash.c`, `src/crash_entry.S`, `src/log_ring.c`: the crash record and the log.
- `src/keys.c`, `src/leds.c`, `src/volume.c`, `src/gauge.c`, `src/accel.c`, `src/radio.c`, `src/bulk.c`: the keys
  and encoders, the LEDs, the volume, the battery gauge, the accelerometer, the FM receiver, the big memory.

## Images

`CMakeLists.txt` builds each as `build/bfin-sim/platform/op1/<name>.ldr` (`tools/mkldr.py`):

- `jimos-os`: the product, carrying the bundled modules as files. `jimos-os-empty` carries none;
  `jimos-os-nostore` never mounts the storage.
- The safety-net images, run from RAM at milestones (docs/first-flash.md): `jimos-os-hangtest`, `-nmitest`,
  `-crashtest`, `-stalltest`, `-bursttest`.
- Measuring and test images, run from RAM: `jimos-os-isolatetest` (S10's fence), `-load` and `-synths` (the audio's
  cost), `-nandread` (the NAND read raw, `tools/nand_dump.py`).

An image reaches a unit only as a released package (`tools/mkpkg.py`, S2, S5), or run from RAM by `./jimos run`,
which builds it, runs `tools/check_safety.py` and checks its package first. The procedure for a new unit:
[docs/first-flash.md](../../docs/first-flash.md).
