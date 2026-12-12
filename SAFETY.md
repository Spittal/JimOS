# JimOS safety rules

JimOS runs on real hardware that people love and that is no longer made.
These rules exist so that no contributor, human or AI, can break an OP-1.

## The two goals

In the owner's words (2026-11-30, 2026-12-01, 2026-12-04): *we need to not
brick the device*, *we must not fry any chips*, and *TE-BOOT is never touched*.
JimOS is a first-party OS: it doesn't plan for going back to anything else, but
TE-BOOT must always be there to install firmware. So:

- **A. Never damage the hardware.** No setting that could overstress a chip:
  a regulator voltage, a charger setting, a supply switched the wrong way, two
  outputs driving one wire, the speaker or the panel pushed past their
  limits.
- **B. TE-BOOT always works.** Whatever JimOS does, holding COM at power-on
  reaches TE-BOOT's menu, and TE-BOOT can install firmware.

Every rule below serves one of these, and says which. They are not dogma
about where knowledge comes from. Evidence is weighed by the risk of what it
justifies:
- TE-BOOT traced in the emulator;
- the stock firmware traced on a unit (Opus plugins, E52);
- TE's code read statically;
- a component's data sheet.

Each of these is good evidence for some things. A harmless setting needs
little; a power setting needs a lot.

| Risk | Examples | What it needs |
|---|---|---|
| **Irreversible: bricks the unit** | OTP, TE-BOOT, the NAND's boot and application blocks | Never done (S1–S3). Only a change to this file, by the owner, can change that. |
| **Could damage a chip** | power manager, speaker amplifier, the panel's supply and controller, a pin driven as an output | Evidence that TE's firmware does exactly this on these boards, checked against the data sheet, plus the owner's approval when the evidence is inferred rather than seen on the bus (S4, S8). |
| **Reversible and harmless** | reads, codec settings within limits, key expanders' inputs, RAM state | A cited source and normal engineering care. A power-off undoes it. |

When a case isn't covered, choose what keeps TE-BOOT reachable and the chips
within their limits, and ask the owner.

Run every mechanical check with `scripts/check.sh`. CI runs the same script.

## How the OP-1 boots, and why goal B holds

1. The chip's **mask boot ROM** (Analog Devices, unchangeable) starts reading
   TE-BOOT from the NAND boot area (blocks 0–1).
2. A short **INIT routine at the start of TE-BOOT** checks COM and the OTP
   key. With COM held, or with no key, it lets the ROM load the rest of
   **TE-BOOT**, which shows its menu. Otherwise it sends the ROM straight to
   the application stored from block 4, decrypting TE's encrypted blocks on
   the way.
3. **The application** is what JimOS replaces.

Observed in op1emu running ADI's real boot ROM and the stock TE-BOOT (E6). On
the unit, every recovery so far has gone this way.

TE-BOOT's COM check runs before any JimOS code. As long as TE-BOOT, the NAND
it lives in and the OTP memory are untouched, a broken JimOS can always be
replaced from TE-BOOT's menu. The application shares the NAND boot area with
TE-BOOT, so installing one writes there, but only through TE-BOOT's own
upload mode, never through JimOS code (S3). Background:
[docs/hardware/boot-chain.md](docs/hardware/boot-chain.md).

A unit that hangs is always recoverable by power: unplug USB, switch off,
then hold COM while switching on. A JimOS image may not handle the power
switch while USB powers the unit (E33).

## Goal B: TE-BOOT always works

### S1. Never write OTP memory

OTP (one-time programmable) memory holds the boot key. A write is permanent.

TE-BOOT itself writes OTP when it finds a file whose name contains `.KEY` on
its upload disk (E15). So the upload disk must hold nothing but the package
being installed (S5's copy procedure checks it).

- Device code must not reference the OTP controller (`0xFFC03600`–`0xFFC036FF`)
  or the boot ROM's OTP entry points (`0xEF000018`, `0xEF00001A`,
  `0xEF00001C`).
- **Enforced by:** `tools/check_safety.py` (source scan of all device code).

### S2. Never modify or replace TE-BOOT

A broken TE-BOOT means desoldering the NAND chip to recover.

TE-BOOT v2.30's upload mode rewrites TE-BOOT (NAND blocks 0–3) only if the
package contains `te-boot.ldr`, and that file's version differs or the
package name contains `FRC` (E15). The application is written from block 4.
Hence:

- **A JimOS package never contains `te-boot.ldr`** (no member of that name,
  in any directory), so TE-BOOT's updater never runs.
- **Package names** are plain 8.3 names ending in `.OP1`, never containing
  `FRC`, `RBT` or `KEY`. TE-BOOT reads `FRC` as "force" and `RBT` as
  "reboot".
- **The application image is at most 8 MiB.** The installer erases 16 MiB
  from block 4 and writes past that into the filesystem without erasing.
  8 MiB leaves room for bad blocks. (The stock image is 2.1 MB.)
- **Restoring stock** uses TE's own `op1_246.op1`, never renamed. Its
  `te-boot.ldr` is the same version, so TE-BOOT skips it.
- No TE-BOOT image, patched or not, is ever stored in this repository.
- **Enforced by:**
  - `tools/check_safety.py`: no `.ldr`, `.op1` or `.key` files tracked;
  - `tools/stock_fw.py`: hash-verified extraction;
  - `tools/mkpkg.py`, which refuses a package breaking any point above: one
    member, `OP1_vdk.ldr`; the name; the sizes; and no block TE-BOOT's INIT
    would decrypt with the unit's key. TE-BOOT's installer was shown to leave
    blocks 0–3 byte-identical for such a package in op1emu (E15 and the
    emulator gate's runs until 2026-12-12, ADR 0021).

### S3. The NAND: TE-BOOT's blocks never, the storage area by a proven driver

A bad write to the boot blocks or the bad-block table is unrecoverable without reflashing the chip off the board.
The owner, 2026-12-04 (ADR 0011): JimOS owns the storage area and treats every file in it as its own; TE-BOOT is
never touched.

- Device code must not touch the NAND flash controller (`0xFFC03700`–`0xFFC037FF`) except in the files listed in
  `NAND_DRIVER_FILES` (program and erase) and `NAND_READ_ONLY_FILES` (read only) in `tools/check_safety.py`.
- **Blocks 0–131 are never programmed or erased** by JimOS: TE-BOOT's (0–3) and the application area its own
  installer manages (4–131). The driver checks the block before every program and erase command.
- **The storage area, blocks 132–4095,** holds one YAFFS2 filesystem that TE-BOOT mounts at every COM start and its
  installer writes into (E119–E121). JimOS writes it only as TE-BOOT reads it:
  - **Well-formed pages only** (E124: TE-BOOT's installer hangs over a malformed page): the driver programs a page
    only with an object id from 0x10, a chunk id other than 0, and the tags' ECC and the data's Hamming ECC right; it
    computes them itself. Spare byte 0 (the bad-block mark) stays 0xFF.
  - **Only an erased page is programmed;** a block is erased only when the filesystem's index shows no live chunk in
    it (free, all dead, or the checkpoint TE-BOOT writes).
  - **Never a bad block:** a block marked bad (spare byte 0 of pages 0 or 1 not 0xFF) is never erased or
    programmed. A block whose program or erase fails is marked bad as the data sheet says, and left.
    **One exception, the owner's, 2026-12-11 (E380, E382, E383):** the 41 blocks JimOS marked between 2026-12-03
    and 2026-12-11 through a fault in its own waits (the chip had not failed them) may each be erased once, by a
    test image run from RAM whose driver carries their numbers (148 to 307; no number comes from outside it). It
    erases a block only if both its marks are still as the survey found them (00h on pages 0 and 1: JimOS's; the
    marks from before JimOS are on page 0 alone), reads every byte back blank, and marks it again if the erase
    fails. The image is never installed, and no installed image carries the routine.
  - **TE-BOOT's files are never removed or rewritten:** `/OP1_vdk.ldr` (its installer's copy of the firmware) and
    `/samsung.dat` (opened at every COM start). The driver refuses them.
  - **A reserve of free blocks** (`JIM_YAFFS_RESERVE`) always stays, so TE-BOOT's installer and its own garbage
    collection find room.
  - **Disk mode** (docs/plans/disk-mode.md, E159): a computer's writes over USB mass storage reach the NAND only as
    files, through the filesystem's own calls (write, stream, rename, mkdir, remove), never as sectors: nothing the
    computer sends names a block or a page. TE-BOOT's files aren't on the disk it sees, and the filesystem refuses
    them anyway. The room it is offered keeps the reserve. The disk is named JIMOS, never OP-1, the name of TE-BOOT's
    upload disk that S5's copy procedure looks for.
- **How the driver was proved** (E134, until 2026-12-12): its emulator suite (refusals outside the area, on bad
  blocks and on protected files; writes, removal and garbage collection read back), then TE-BOOT in op1emu mounting
  the result, opening its files, installing a package, and booting JimOS after it, with blocks 0–131 unchanged but
  for the installer's own writes. Since then it has run on the unit. op1emu is no longer part of this repository
  (ADR 0021): a change to the driver's checks (the block ranges, the page and erase rules, the protected files, the
  reserve) needs the owner's approval, and the owner may ask for it to be re-proved in op1emu, run locally, first.
- **No code sends SET FEATURES (EFh):** a feature survives the NAND's RESET and lasts until power-off (Micron
  MT29F4G08ABBDA, "Feature Operations", p. 49), so a watchdog restart would leave it set while the boot ROM reads
  TE-BOOT. No code sends the NAND's OTP commands.
- A new file in `NAND_DRIVER_FILES` needs the owner's approval.
- **Enforced by:** `tools/check_safety.py` (the controller's files and commands), the driver's run-time checks.

### S5. What reaches the unit

The owner's decision, 2026-12-12 (ADR 0021): the emulator gate, which
installed and booted every image through TE-BOOT in op1emu before it could
reach the unit, is gone, and op1emu with it. The core is stable, modules are
built on it and fenced from the hardware (S10), and JimOS installs only
through TE-BOOT's own installer, which a package can't redirect (S2). The
checks that remain are the ones that run everywhere: `tools/check_safety.py`
on the source and `tools/mkpkg.py` on the package. Work on the guarded
drivers is checked on the unit with the owner (S3, S4, S8); op1emu may be
run locally for it, but nothing in the repository needs it.

- **Releases.** `tools/mkpkg.py release` checks a package against every S2
  rule and copies it to `build/release/`. Only released packages are
  installed.
- **Copying to the unit.** No tool in this repository writes to a device or
  to a `/Volumes/` path. A released package is copied to TE-BOOT's upload
  disk by the owner, or by an agent the owner has asked to in that session.
  The procedure:
  1. Check that the disk holds nothing but `.fseventsd`, so no stray
     `.KEY` file (S1).
  2. `cp -X`, then `sync`.
  3. Remove any `._` file.
  4. Compare the copy's SHA-256 with the release's.
  5. Eject.
- **The restart request** (the owner's decision, 2026-11-30, E34).
  `tools/op1_usb.py --reboot` sends a running JimOS image one USB vendor
  request with no data (request 2, value 0x7E57). The image restarts
  through its watchdog, so the owner can reach TE-BOOT with COM held while
  USB powers the unit. Nothing is stored.
- **Developer commands** (the owner's decision, 2026-11-30).
  `tools/jimos` may send a running JimOS image five kinds of command:
  - an image to run from RAM;
  - a module to load into RAM (ADR 0018: `jimos module push`, the file
    staged with request 4's chunks, then request 15 with its length and
    CRC-32; the core links it against its exported API and the main loop
    loads it into SDRAM, `platform/op1/src/os_main.c`; value 0x7E57 and no
    other: 0x7E58 and 0x7E59, which loaded a copy privileged or with granted
    capabilities, are refused since E276. The file runs as its manifest
    says, S10);
  - input events;
  - the storage's files (M6, the owner's approval, 2026-12-03: "yup!" to a
    backup and restore over USB; ADR 0011, 2026-12-04: the storage is files):
    `jimos ls`, `pull` and `backup` read them (request 9); `jimos push`,
    `rm` and `restore` write or remove them (requests 10–12,
    `platform/op1/src/store_usb.c`);
  - the clock (the owner's decision, 2026-12-09: "have a general setting
    called set clock and the user can run it on their own and we'll build a
    little UI in to change it as well"): `jimos clock` reads the unit's date
    and time (request 16, device to host); `jimos clock set` sets them
    (request 16, host to device, value 0x7E57, 7 bytes: the year, month,
    day, hour, minute and second). The core checks the date as it checks a
    module's `time-set` request, and the write is S11's. Only this command
    sets the clock: no other command does it as a side effect.

  Limits:
  - The receiver writes only SDRAM and L1, never NAND, OTP or an I²C
    register. Nothing it receives persists: the next power-on runs the
    installed image, and COM still opens TE-BOOT. The one exception is a
    file written. It goes through the storage's own calls (`jim/hal.h`),
    which refuse TE-BOOT's files, and replaces the old file only after a
    CRC-32 over all of it matches. From there it reaches the NAND only as
    any file does: S3's driver, blocks 132–4095. Nothing received names a
    block or a page. The other is the clock: the date and time asked for
    stay in the real-time clock, written as S11 says and no other way.
  - The loader arms an 8-second watchdog. An image that hangs restarts the
    unit into the installed image (tested, E45).
  - An image run from RAM is built with the same rules compiled in;
    `jimos run` builds it, runs `tools/check_safety.py` and checks its
    package (S2) before sending it.
  - A module can only link against the core's exported API, which has no
    I²C, NAND or OTP access. Isolated, that and user mode are a fence. A
    module whose manifest says privileged is not fenced (S10): push one only
    if you'd build its source into the image.
  - Commands go only to a device answering as JimOS (1209:0001).

  A RAM run is a warm start. It inherits the chips' state from the image
  before it, so a power-up sequence is judged only from a cold boot (E55).
- **Enforced by:**
  - `tools/mkpkg.py`, `tools/jimos.py`'s `run`;
  - `tools/check_safety.py`, which rejects code addressing `/Volumes/`
    outside `tools/device/`;
  - review.

### S7. The first-flash checklist (human)

Before the first JimOS install on any unit, the owner confirms:

1. Holding COM at power-on shows the TE-BOOT menu.
2. Installing stock `op1_246.op1`, or the package the unit runs now (an
   Opus one, for example), from that menu works on this unit, and that file
   is at hand.
3. The battery is charged and USB is connected.
4. With TE-BOOT's menu showing and USB unplugged, the power switch turns the
   unit off.
5. The unit's panel variant has a script in `panel_sequence.def` (S8),
   confirmed by evidence from the unit itself: the stock firmware's display
   registers read on it (E23). The TE-BOOT menu's look isn't enough
   (E20–E26).
6. The package is from `build/release/` (S5), and the upload disk holds
   nothing else (S1).
7. The unit's own content (tapes, patches) is backed up.

The procedure: [docs/first-flash.md](docs/first-flash.md).

## Goal A: the chips

### S4. Chip writes go through the allowlist

On the I²C bus:
- the power manager (0x09, an LTC3576) sets regulator voltages, enables
  regulators and runs the battery charger;
- the speaker amplifier (0x58) drives the speaker;
- expander 0x20's port B switches the panel's supply and reset;
- other expander outputs may switch rails too.

A wrong value can damage hardware.

- **One driver.** The I²C controller (`0xFFC01400`–`0xFFC014FF`) may be
  touched only by `platform/op1/twi.c`.
- **Writes** are only the `(device, register, value)` triples listed in
  [`platform/op1/twi_allowlist.def`](platform/op1/twi_allowlist.def). The
  driver refuses and logs any other write at runtime.
- **Commands** (the owner's approval, 2026-12-08: the FM receiver, E208,
  E210): a device that takes a command byte and arguments rather than
  registers (an Si47xx: AN332) is written only whole byte strings listed
  as `JIM_TWI_COMMAND(device, length, "source", bytes...)`, 1 to 8 bytes,
  each one exactly; nothing else is sent to it. Only a device with a status
  read (below) may have commands, and none of its register writes. Sources
  as for writes; a command that can't harm the device or the board (it
  tunes, sets a property, reads status) may cite the device's programming
  guide (`DS`). One field of a command may vary (the owner's approval,
  2026-12-08, the radio's tuning, E213): `JIM_TWI_COMMAND_RANGE(device,
  length, "source", at, low, high, bytes...)` lists the command with a
  16-bit big-endian field at byte `at` that may take any value from `low` to
  `high`; every other byte is fixed. The driver refuses a value outside the
  range.
- **Every entry cites its evidence:**
  - `E<n>`: an experiment in the log that shows it. That may be TE's
    firmware writing it on the bus (TE-BOOT in op1emu, E3; the stock
    firmware captured on a unit, E52), or TE's code read statically and
    confirmed on a unit (the driver's saved copy of the register, for
    example).
  - `DS <document> <revision> p<page>`: a data sheet. Allowed only for
    devices that can't damage hardware, never for the power devices below.
- **Power devices** are the power manager (0x09), the speaker amplifier
  (0x58), and expander 0x20 (the panel's supply). For these:
  - a value needs evidence that TE's firmware writes that value on these
    boards, checked against the device's data sheet where we have it
    (`local/datasheets/`);
  - a value seen on the bus may be added with that citation;
  - a value only inferred (static reading, a saved copy) needs the owner's
    approval, recorded in the experiment log.
- **Approved inferred writes so far:**
  - `0x27 0x0A 0x20`: expander 0x27's GP5 high, before the stock audio
    set-up (2026-11-30, E44). Since seen on the bus (E52).
  - `0x09 0x01 0xFE`: the power manager's regulator enables (2026-12-01,
    E54). Per the data sheet it keeps regulator 3's voltage at its power-on
    value, sets the I²C enables of regulators 1–3, and leaves USB
    on-the-go power off.
  - `0x20 0x15 0x29`: expander 0x20's OLATB with B0 high, the panel's
    supply bits (3, 5) as they run (0x28) (2026-12-08, E211, E213). B0 is
    an output (IODIRB 0xC0) switching the codec's line input from the FM
    receiver (0) to the line-in jack (1), as TE-BOOT's own input selector
    sets it; it is written only when OLATB reads 0x28 or 0x29, and back to
    0x28 (TE-BOOT's own value) for the radio.
- **The codec (0x1A)** is an audio converter, not a power device. The worst
  a wrong value does is silence, noise or loud output. Its entries may cite
  the data sheet, within limits the checker enforces:
  - registers R0–R9 and R15 only;
  - headphone volume never above 0 dB;
  - the codec's oscillator and clock output never powered down, since other
    parts of the board may use them.

  The codec driver writes nothing until the codec acknowledges a probe. It
  follows the data sheet's power-up order: outputs last, the digital core
  after the VMID delay, the DAC muted until then.
- **Reads** are only those listed in
  [`platform/op1/twi_reads.def`](platform/op1/twi_reads.def):
  - 1 or 2 bytes from a register, each with a source (`E<n>`, `E<n> pair`
    or `DS ...`);
  - or, for a device that answers this way, a **status read**: its address
    and 1 to 16 bytes read (the status, then a command's response), no
    register byte sent (`JIM_TWI_STATUS_READ`),
    with a source. Only where the device's documentation says a bare read
    returns status and changes nothing (the owner's approval, 2026-12-08:
    the FM receiver at 0x11, an Si47xx, AN332's 2-wire section, E208). To
    such a device a register byte would be a command, so its register reads
    stay unlisted;
  - a read changes no setting. Reading an expander's GPIO or INTCAP clears
    its pending interrupt, as TE's own drivers do;
  - the power manager is write-only. A read gets no answer.
- **Enforced by:**
  - `tools/check_safety.py`: the driver boundary; every write entry's
    source, with data sheets refused for power devices and the codec's
    limits; every read entry's form and source;
  - the driver at runtime, which refuses anything unlisted.

### S8. Pins, and the panel

Two outputs driving one wire can damage both chips. The OLED panel's
controller has registers that look like its own power supply
(docs/hardware/display.md). A wrong value there could damage the panel.

- **One driver.** These may be touched only by `platform/op1/panel.c`
  (`PANEL_DRIVER_FILES` in `tools/check_safety.py`):
  - GPIO ports F, G and H (`0xFFC00700`–`0xFFC0074F`,
    `0xFFC01500`–`0xFFC0154F`, `0xFFC01700`–`0xFFC0174F`);
  - the SPI controller (`0xFFC00500`–`0xFFC005FF`);
  - the pin function and multiplexing registers (`0xFFC03200`–`0xFFC032FF`).
- **The panel's start-up is a recording.** The driver plays only the scripts
  in [`platform/op1/panel_sequence.def`](platform/op1/panel_sequence.def), in
  order.
  - They hold every word TE-BOOT put on the panel's bus, every read and
    pause, the pin set-up, the hand-over to the PPI, and the per-frame
    command. They are generated from a pin-level trace of TE-BOOT
    (`tools/panel_script.py`), each step with its provenance.
  - The driver never waits less than TE-BOOT did, and preserves every pin it
    doesn't drive.
- **It fails closed on the panel variant.** It reads the codec's register 0
  as TE-BOOT does: nonzero means the SAMSUNG script, and zero or no answer
  means the parallel-bus family. Within that family, it continues past the
  probe where TE-BOOT's paths part only in a variant the answers positively
  identify; any other answer stops it. An image built for a unit whose owner
  confirmed the variant (S7) may continue in that variant's script and no
  other (`--confirmed`). No frame is sent unless a whole script has played.
- **Pin settings beyond the panel's script** (amended 2026-12-01, the
  owner's decision: TE's firmware means the stock application as much as
  TE-BOOT, a boot loader):
  - **Seen on this board:** a setting that TE's firmware (TE-BOOT or the
    stock application) was seen making on this board, read from the unit or
    captured on its bus, is allowed on that evidence. The driver sets
    exactly those values and cites the experiment. No per-item approval, as
    with S4's values seen on the bus.
  - **Only read in TE's code** (static reading, a saved copy): this needs the
    owner's approval, recorded in the experiment log.

  The settings so far, all on the Samsung path, each approved by the owner
  before this amendment:
  - the stock audio pins, `PORTG_MUX` 0x0550 then `PORTG_FER` 0x8FFC, which
    hand SPORT0's pins to the codec (2026-11-30, E23, E43);
  - PG1 as an output, driven high, as the stock firmware's power code does
    (2026-12-01, E52);
  - `PPI_DELAY` 0 instead of TE-BOOT's 29, so the panel shows its first 30
    rows (2026-11-30, E32, E33). It times the PPI's output and writes no
    panel register.
- **The panel's supply off at standby** (the owner's approval, 2026-12-01,
  E75, E76: read in the stock application's code). With the power switch
  off, JimOS stops the video (frame timers, PPI, DMA), then writes 0x20
  register 0x15 (OLATB) = 0x00, which switches off the panel's supply bits 3
  and 5. TE-BOOT itself writes that value during its panel start-up (E3),
  and the stock application clears the same two bits at switch-off. PH9 is
  already low (the panel script drives it low and nothing raises it). The
  panel isn't powered again until the unit restarts: switching on restarts
  through the watchdog, as the stock application does, and TE-BOOT's panel
  start-up runs again.
- **The power manager's enables in the compare.** `0x09 0x01 0xFE` (S4) is
  accepted after the panel's set-up, once, on the Samsung path. Every other
  write to the panel's I²C devices (0x09, 0x20) must equal TE-BOOT's.
- **Enforced by:**
  - `tools/check_safety.py`: the source scan; every script step well formed
    with a `P<n>` source; no bus traffic before the pin set-up; no pause
    over a second; every I²C step in S4's allowlist; nothing after the
    hand-over but the per-frame command; each variant's script equal to
    DEFAULT's up to the probe that names it.
  - Review of the driver.
  - **A change to the start-up** (`panel.c`, `twi.c`, `panel_sequence.def`,
    the pin set-up before the hand-over, or the order they run in) is run
    first on the unit with the owner present, from a cold boot (E55). Until
    2026-12-12 the emulator gate compared each image's start-up with
    TE-BOOT's in op1emu for every variant (ADR 0021); the owner may ask for
    that compare, run locally, before a change of this kind.

### S11. The real-time clock: only the time, set when the owner asks

The processor's real-time clock (`0xFFC00300`–`0xFFC003FF`; HRM rev 1.2
ch. 14) keeps the date and the time of day on its own supply while the unit
is off. A wrong time damages nothing, and nothing in the boot chain above
is known to read it. But its alarm and stopwatch can interrupt or wake the processor (pp. 14-14 to
14-17), and a prescaler switched off makes it count 32768 times too fast
(p. 14-6). So its registers aren't open to any code.

- **One driver.** Only `platform/op1/src/rtc.c` (`RTC_DRIVER_FILES` in
  `tools/check_safety.py`) names the clock's registers.
- **What it may write, and for what:**
  - `RTC_STAT` (`0xFFC00300`): the date and the time of day, when the owner
    asks: `jimos clock set` (S5), or the clock page on the unit, confirmed
    (the `time-set` service, ADR 0020). Never as a side effect of anything
    else. The core checks the request first: a real date from 2011-01-01 to
    2099-09-18, the range the 15-bit day count holds from the stock
    firmware's epoch, 2010-01-01 (E84).
  - `RTC_PREN` (`0xFFC00314`) = 1, the prescaler on: only as the first step
    of such a set, and only when it reads 0 (a clock whose supply was lost:
    Table 14-2, p. 14-18, "Power on from no power"). It is the one value the
    stock firmware's own clock set-up writes (E84), and the manual calls it
    safe at every boot (p. 14-6). Never 0.
- **What it never touches:** `RTC_ALARM`, `RTC_SWCNT` and `RTC_ICTL` aren't
  named anywhere: the alarm, the stopwatch and the interrupt enables stay as
  they are, and no RTC interrupt is enabled. `RTC_ISTAT` (`0xFFC00308`) is
  only read, for its write-pending bit; none of its flags is cleared.
- **On what authority.** This is an exception to S4's rule that a write
  needs evidence from TE's firmware. The stock firmware was seen reading
  `RTC_STAT` and writing `RTC_PREN` = 1 (E84), never writing `RTC_STAT`.
  The owner, 2026-12-09: "Yeah, I'm totally fine with the exception to just
  do the normal way of setting the clock." The normal way is the manual's,
  HRM rev 1.2 ch. 14:
  - "Register Writes", pp. 14-8 to 14-9: a write is held and lands on the
    clock's next 1 Hz tick; the write-pending bit says so; a register isn't
    written again, or read back, while it is set.
  - "Write Latency", p. 14-9: a write is posted just after a tick, and the
    hardware adds the second that passes before it lands.
  - "Setting Time of Day", p. 14-13, and Figure 14-4, p. 14-20: the fields
    of `RTC_STAT`; 32-bit accesses only.
  - "Prescaler Enable", pp. 14-5 to 14-6, and Table 14-2, p. 14-18.
- **It never waits in place.** A set is asked for and lands over later
  main-loop passes (two seconds at most); the audio path is never held up.
  A write cut short by a restart or by power-off is dropped by the hardware
  (p. 14-9) and the old time stays.
- **Enforced by:** `tools/check_safety.py`: the clock's registers, by name
  or address, outside the driver; in the driver, any of its addresses but
  the three above, the three names never touched, and any write but a plain
  assignment to `RTC_STAT` and `RTC_PREN = 1`. Review of the driver.

## Everywhere

### S6. Teenage Engineering's material stays local

You own your OP-1 and your copy of its firmware; nobody else can receive them
from this project.

- These live only under `local/` (git-ignored):
  - TE firmware, assets, samples, NAND images and OTP dumps;
  - captures of the stock firmware's behaviour, such as the bus tap's logs;
  - tools built from TE-derived kits, such as Opus plugins.

  Facts learned from them (register values, sequences) go into the
  experiment log in our own words.
- **Enforced by:**
  - `.gitignore`;
  - `tools/check_safety.py` (forbidden file types, OTP-sized dumps);
  - review.

### S10. Module files: isolated unless the manifest says privileged (ADR 0019, 0020; amended 2026-12-09)

Every module is a file (ADR 0018). A module file runs **isolated** unless
its manifest says `"privileged": true`; then it runs as JimOS's own code
does. Accepted 2026-12-08 with an owner's grant in front of privileges, and
of two capabilities since E273. The owner removed both grants on 2026-12-09
(E276):

- on capabilities: "just asking for the grant in the manifest file is good
  enough. I don't think I need to manually grant it when I install ... a
  little bit too much security for a casual user to worry about."
- on privileges: "I actually think that privileged should also just be in
  the manifest. I think it's totally fine. For the user to read that in a
  description of the module before they download and install it ... only
  request privilege access if you absolutely need to, I think it should be
  treated just like grants and just be privileged: true. But [as] in Docker,
  it should be highly advised against if you don't need it."
- on the storage's limits: "let's just not set storage limits unless it
  becomes a problem. Just drop that whole idea."

What is true now:

- **A file has what its manifest declares, however it arrives:** `jimos
  module install`, `jimos module push`, or a `.jmod` copied into `modules/`
  in disk mode. Nothing on the unit asks and nothing is kept: the storage's
  `system/privileged` is no longer read or written, and `--privileged`,
  `--grant`, `jimos module grant` and `revoke`, the question on the unit and
  request 15's values 0x7E58 and 0x7E59 are gone.
- **The owner's protection is reading what a module declares before
  installing it.** `jimos module install`, `info` and `list` print it:
  privileged first and in capitals, with the author's reason when the
  manifest gives one (it is optional), then the capabilities that change the
  unit or keep something on it. The stack's second page shows the same on
  the unit. A file copied in by hand in disk mode is shown by nothing before
  it loads.
- **Privileged is unfenced. This rule does not protect the unit from a
  privileged module.** It runs in supervisor mode: every MMR, every byte of
  memory, the NAND controller, OTP, the I²C and the pins are in its reach,
  and a fault in it restarts the unit.
  - The file's check (below) still runs on it and stops the plain cases,
    but it can't see an address computed at run time, so against a
    privileged module it protects nothing.
  - S1-S9 bind JimOS's own modules, the ones in this tree: `check_safety.py`
    reads `modules/` as it reads the core. **Nothing on the unit enforces
    S1-S9 against a third party's privileged file.** Such a file can break
    either goal: push a chip past its limits, or erase TE-BOOT. Installing
    one is trusting its author as you trust this repository.
  - So it is highly advised against. Every kind of module runs isolated
    (the tape, the mixer and the recorder since E285, the utilities since
    E288; ADR 0019), and `jimos module check` and the build warn whenever
    a module declares it. Of JimOS's own modules none declares it (E289).
- **A capability is a service of the core's** (ADR 0020). A module has only
  the services its manifest declares; every other is null. An isolated
  module with every capability still runs in user mode and reaches no MMR:
  the core carries out each request and checks it. Two change the unit for
  everyone or keep something on it:
  - `storage` (E270): files in its own folder, `data/<its id>/`, through the
    core's store (ADR 0011), carried out by the core in the main loop after
    the module's call. The folder's name is the core's; the file's name is
    checked by the store's rule (no slash, no leading dot, 24 characters),
    so no request reaches another folder, `system/` or TE-BOOT's files. An
    isolated module's pointer and length must lie in its own memory. A read
    is at most 8192 bytes, two requests a callback, asked only from the main
    loop's callbacks. **There is no size limit and no ration of writes**
    (E270's 32 KB a file, 32 files, 256 KB a module and 16 writes then one
    every 4 seconds are gone, by the owner's decision above). So a module
    with `storage` can fill the storage, and can wear the flash by writing
    without pause. Neither touches goal B: its writes reach the NAND only
    through S3's driver, blocks 132-4095. Goal A's concern is the flash's
    life: what a module that never stops writing costs it has not been
    measured.
  - `screen-set`: the safe area, checked by the core (never less than half
    the screen), kept until the next start.
- **Isolated, it runs in user mode** (PRM rev 2.2 ch. 3). Every callback the
  core makes into it is an isolated call (`platform/op1/src/isolate_entry.S`),
  made only at the loader's entry points (`core/os/src/modules.h`). In user
  mode:
  - no MMR can be reached (p3-4: any access is an exception);
  - no protected instruction runs (p16-3).

  So it can't reach a chip, a pin, the NAND, OTP or the panel: every path to
  them is an MMR the core alone touches, under S1-S4 and S8.
- **It writes only its own memory.** The data CPLBs (ch. 6, p6-63) mark no
  page of the core's writable in user mode. Only these are:
  - its windows in the isolation arena (0x03C00000 and 0x01C00000, 4 MB
    each): its states, its bulk;
  - the big memory of the role it holds, lent to it (E286): the
    multitrack's tape memory, the album recorder's ring. Whole 4 MB pages
    with nothing of the core's in them (never the core's write-back page,
    `.persist`, the code or the arena), user-writable only while a call of
    that module is the one being made (CPLB_USER_WR, PRM rev 2.2 Figure
    6-24, p6-63), and for no other module's call;
  - the call's context: its exchange and its stack (the audio path's a
    4 KB page; the main loop's the arena's second MB, E331);
  - during any of its main-loop calls, the draw window (the rest of that
    MB): its canvas's list and the UI kit's working state (E234), scratch
    the core sets up anew for each drawing call and checks after it.

  A write anywhere else is an exception.
- **Its stack is its own, and its only stack limit** (E331; the owner,
  2026-12-10: "limiting right now feels premature"). The audio path's user
  stack is 1248 bytes, the main loop's 256 KB, each at the bottom of its
  context with a guard page below that no module is ever given: a stack run
  past its end is a fault there (PRM rev 2.2 p6-63, Table 4-13 p4-43), and
  the module is stopped as for any fault. Nothing else is written. A
  privileged module runs on the core's stack, and `mkjmod` and the loader
  hold it to `JIM_MODFILE_STACKS`, so the image's stack check stays true.
- **It has a budget.** The core timer (HRM rev 1.2 ch. 11) stops a callback
  that runs over it:
  - from the audio path, 400 000 cycles (a third of a block);
  - from the main loop, 100 ms.
- **What it asks of the core is checked.**
  - Its requests (`post`) go through the reducer after the call.
  - It draws with the UI kit's own code, in its user mode, into a list in
    its draw window. The kit calls no module code and reaches no hardware.
    After the call the core copies the list and checks the copy before it is
    played: every call's kind and length, every clip, fill and image clamped
    to the module's area, every text ended, every path's words, every image's
    pixels memory, never an MMR (`jim_list_check`, E234). **The worst a bad
    module can do is draw anything inside its own area, for a frame.**
  - No service writes an MMR at its word. The storage service's writes are
    the core's own store's, to the files above; the radio's tune is the
    core's driver's, to a frequency inside the band.
- **A fault, a bus error, an overrun or a list the library can't have
  written stops it.** The call returns to the core and the module is never
  entered again. Its name and what it did go to the log and the screen. It
  is unloaded and the OS goes on, audio included.
  - A bus error (the hardware error interrupt, PRM rev 2.2 pp. 4-71 to
    4-73: an access the bus can't complete, HWERRCAUSE 0x03) taken while a
    module's call is open, or found latched as it ends, is that module's
    fault (E251). Any other hardware error, or one outside a call, goes to
    the crash report as before.
- **A file is checked before it loads** (E250), privileged or isolated, by
  the build (`tools/mkjmod.py`) and again by the loader, which refuses it
  with the reason: a protected instruction, a system register, an MMR's
  address, a jump out of its own code, a relocation that patches anything
  but its own field. **This is a first line, never the protection:** it
  can't see an address computed at run time. For an isolated module, user
  mode and the CPLBs above are what hold, checked file or not. For a
  privileged one nothing holds.
- **What the core restores** after every call:
  - the loop and circular-buffer registers;
  - CYCLES (writable in user mode, p21-29; S8's waits count on it);
  - the stack of a call it preempted (E222).
- **Privileged**, a module runs in supervisor mode with no fence (above).
  Reading its manifest, and trusting its author, is the review: install only
  what you'd build into the image.
- **Enforced by:**
  - the user-mode call and its handlers (`platform/op1/src/isolate_entry.S`,
    `isolate.c`, `crash_entry.S`), the CPLB tables (`cache.c`);
  - the loader (`core/os/src/modules.c`, `isolate.c`), the services
    (`core/os/src/services.c`, `modstore.c`; `tests/test_services.c`,
    `tests/test_modstore.c`: a path that escapes, a pointer outside the
    module's memory, a forged request, an undeclared capability), the
    file's check (`core/os/src/modfile.c`, `tools/mkjmod.py`; its bad files:
    `tools/test_modcheck.py`, in `scripts/check.sh`) and the list's check
    (`core/gfx/src/list.c`);
  - the test image `jimos-os-isolatetest` (E220-E222, E234). Each of these is
    caught on the unit: a module reading an MMR, writing the core's memory,
    spinning on the audio path and in the main loop, moving CYCLES, having
    the kit write outside its window for it, writing outside it while
    drawing, leaving a list of no kind, drawing an image at an MMR, and
    causing a bus error from the audio path and from the main loop (E251).
    Each of the 29 bad files is refused by the loader on the unit (E250).

## Changing these rules

- Changes to this file, `tools/check_safety.py` or `panel_sequence.def` go
  in a dedicated commit that explains the change and its evidence. A change
  that touches goal B's hard lines (S1–S3, S5's release check) needs the
  owner.
- Allowlist and read entries may go in the commit that needs them, each with
  its source. A power device's inferred value needs the owner's approval,
  recorded in the experiment log first.
