# JimOS safety rules

JimOS runs on real hardware that is no longer made. These rules keep an OP-1 from being broken. They are short,
because JimOS's shape does most of the work. Each rule's exact limits, approvals and evidence are in
[docs/safety-in-full.md](docs/safety-in-full.md), under the same number.

## Why you can work without fear

- **A broken JimOS is always replaceable.** TE-BOOT, the boot loader, runs before any JimOS code. Holding COM at
  power-on reaches its menu, and it installs firmware. JimOS is installed only by TE-BOOT's own installer, which a
  JimOS package can't redirect. A unit that hangs is recovered by power: unplug USB, switch off, hold COM, switch on.
- **A module can't reach the hardware.** It runs isolated, in user mode (S10): no chip, pin, NAND, OTP or panel is
  in its reach. One that faults or runs over its budget is stopped and named on screen; the rest plays on.
- **The core reaches the hardware only through `jim/hal.h`.** Work on the core, the UI or a module is done in the
  simulator, where there is no hardware to break.
- **The few files that do touch a chip refuse what isn't listed,** at run time, and `tools/check_safety.py` (in
  `scripts/check.sh`) scans every source file for hardware access outside them.

So: writing a module, or working on the core or the UI, you can't brick a unit or fry a chip, and you need nothing
below but the three absolutes. The rest of this file is for work on a guarded driver, the package tools, or what is
sent to a unit.

## The two goals

- **A. Never damage the hardware.** No chip pushed past its limits: a regulator voltage, a charger setting, two
  outputs driving one wire, the speaker or the panel overdriven.
- **B. TE-BOOT always works.** COM at power-on reaches its menu, and it can install firmware.

## The three absolutes

Nobody does these, in any file, for any reason. Only the owner, changing this file, can change that.

1. **Never write OTP memory** (S1). No code references the OTP controller or the boot ROM's OTP entry points. The
   upload disk never holds a file whose name contains `.KEY`: TE-BOOT programs OTP from one.
2. **Never write TE-BOOT** (S2, S3). NAND blocks 0 to 131 are never programmed or erased by JimOS. TE-BOOT's two
   files in the storage, `/OP1_vdk.ldr` and `/samsung.dat`, are never removed or rewritten. A JimOS package never
   contains `te-boot.ldr`, and its name never contains `FRC`, `RBT` or `KEY`.
3. **Never create a tool that writes to a device or a `/Volumes/` path** (S5). The exceptions are the restart
   request and the developer commands to a running JimOS image, listed under S5.

## What reaches a unit (S5, S7)

- **Into RAM, freely:** `jimos run` (an image, built, scanned and package-checked first), `jimos module push`,
  `jimos do`, the file commands, `jimos clock set`. Nothing but a file written or the clock outlasts a power-off, and
  a watchdog restarts an image that hangs. The unit has one holder at a time (docs/parallel.md).
- **An install, only when the owner asks, in that session.** Only a package made by `tools/mkpkg.py release` is
  installed. The copy to TE-BOOT's upload disk: check the disk holds nothing but `.fseventsd`; `cp -X`, then `sync`;
  remove any `._` file; compare the SHA-256; eject.
- **Before the first install on any unit,** the owner goes through S7's checklist (docs/first-flash.md).

## If you work on a guarded driver

Each of these has one file that may touch it. The scan refuses any other; the driver refuses what isn't listed.
Read the rule in full, and the chip's manual, before changing one.

| Rule | What | The one place | The rule in a line |
|---|---|---|---|
| S3 | The NAND | `NAND_DRIVER_FILES` in `tools/check_safety.py` | Blocks 132 to 4095 only, well-formed pages, never a bad block, a reserve kept, no SET FEATURES. A change to its checks, or a new driver file, needs the owner. |
| S4 | The I²C chips | `platform/op1/twi.c` | Writes and reads only as listed in `twi_allowlist.def` and `twi_reads.def`, each citing its evidence. |
| S8 | Pins, SPI, the panel | `platform/op1/panel.c` | The panel's start-up plays `panel_sequence.def`, a recording of TE-BOOT's, and stops on a variant it can't identify. A change to the start-up is run first on the unit, from a cold boot, with the owner present. |
| S11 | The real-time clock | `platform/op1/src/rtc.c` | Only the date and time, only when the owner asks; the alarm, the stopwatch and the interrupts are never touched. |

**Evidence for a chip write** is weighed by what it risks:

| Risk | Examples | What it needs |
|---|---|---|
| Could damage a chip | the power manager (0x09), the speaker amplifier (0x58), expander 0x20 (the panel's supply), a pin newly driven as an output, a panel register | That TE's firmware does exactly this on these boards, checked against the data sheet. Seen on the bus: the citation is enough. Only inferred (read in TE's code): the owner's approval, recorded in the experiment log first. |
| Harmless and undone by a power-off | reads, the codec within its limits, expander inputs, the FM receiver's commands | A cited source (an experiment or a data sheet page) and normal care. |

When a case isn't covered, choose what keeps TE-BOOT reachable and the chips within their limits, and ask the owner.

## Modules (S10)

- **Isolated** unless its manifest says `"privileged": true`. Isolated, user mode and the memory fence hold whatever
  the file contains; the check at build and at load is a first line only.
- **Privileged is unfenced.** Such a module runs as the core does, and nothing on the unit holds it to these rules:
  installing one is trusting its author as you trust this repository. None in this tree declares it; declare it only
  if nothing else can work.
- **A module has only the services its manifest declares.** The owner's protection is reading what a module
  declares before installing it (`jimos module info`).
- `tools/check_safety.py` reads `modules/` here as it reads the core.

## Teenage Engineering's material stays local (S6)

TE firmware, assets, samples, NAND images, OTP dumps and captures of the stock firmware live only under `local/`
(git-ignored), and so does a unit's personal data (device ids). Nothing from `local/` is committed, and no TE code is
copied from anywhere. Facts learned from them go into the experiment log in our own words.

## Changing these rules

- A change to this file, docs/safety-in-full.md, `tools/check_safety.py` or `panel_sequence.def` goes in a dedicated
  commit that explains the change and its evidence. A change to the three absolutes or to S5's release check needs
  the owner.
- Allowlist and read entries may go in the commit that needs them, each with its source. A power device's inferred
  value needs the owner's approval, recorded in the experiment log first.
- There is no CI. `scripts/check.sh`, run before every commit, is the mechanical gate.
