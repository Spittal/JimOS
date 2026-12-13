# The first flash: installing JimOS on an OP-1

This is the procedure for SAFETY.md S7. A new unit starts from the JimOS
package: `jimos-os` (`platform/op1/src/os_main.c`), built and released as
below, and installed by TE-BOOT's own installer. There is no smaller first
image.

## Why the escape route holds

TE-BOOT lives in NAND blocks 0–3. Holding COM at power-on starts it before
anything in block 4, where the application goes, is read (E6). The JimOS
package has no `te-boot.ldr`, so TE-BOOT's installer never rewrites itself
(S2), and `tools/mkpkg.py` refuses a package that has one (S5).

Whatever the image does, these two steps bring back the menu, from which a
firmware package installs again:

1. Power off (with USB unplugged: see "Recover").
2. Power on with COM held.

## Build and release

```sh
cmake --build --preset bfin-sim
python3 -I tools/mkpkg.py build build/bfin-sim/platform/op1/jimos-os.ldr build/pkg/JIMOS.OP1
python3 -I tools/mkpkg.py release build/pkg/JIMOS.OP1
```

`release` checks the package against every S2 rule first. Only
`build/release/JIMOS.OP1` goes to the OP-1.

The module SDK of the same release, for authors to download:
`./jimos sdk package` writes `build/sdk-package/jimos-sdk-VERSION-SYSTEM-CPU.tar.gz`,
its `.sha256`, and `jimos-sdk-VERSION-toolchain-source.tar`, the source of the
compiler it carries, which is published beside it (GPL). It refuses an SDK that
holds a path of this computer's or would not run on another; then it proves the
download unpacked elsewhere, with a stock PATH. One per system: run it on each.

`jimos-os` carries the bundled modules as files and writes them into the
storage's `modules/` folder at its first start (ADR 0018). Two other images
install the same way:

| Image | What it is |
|---|---|
| `jimos-os-empty` | `jimos-os` carrying no module files: it starts with what the storage's `modules/` folder holds |
| `jimos-os-base` | `jimos-os` carrying a bare minimum set for testing modules one by one: tempo, voice, tape, mixer, recorder, gears, status. It adds to the storage's `modules/` folder and never removes: remove the other files, never its own (a seeded file you removed is never written back, ADR 0018; `jimos module install` puts one back) |
| `jimos-os-nostore` | `jimos-os` that never mounts the storage: an installed image to come back to when something on the drive stops start-up |

**Versions** (the owner, 2026-12-07, 2026-12-12): JimOS has one version, `JIM_OS_VERSION`
(`core/os/include/jim/os.h`), and nothing else states a number: the unit shows it and logs it at start, a module
reads it through the `system` service, and the build files carry none. USB names the device plain "JimOS", never with
it (2026-12-11). Every image made for the owner bumps `JIM_OS_VERSION`, and its package is `JIMOS-<version>.OP1`
(TE-BOOT matches `.OP1` in the 8.3 short name, so any name works that has no `RBT`, `FRC` or `KEY` in it). A release
is tagged `v<version>`, the package attached; only the images the owner picks become releases.

**Before a release, from the release commit (E95):**
- `scripts/check.sh --device` passes, and the image runs from RAM (a dry run: mounted, the setup restored, 0 late,
  no warning; what changed, tried on the unit).
- A release that changes the panel or I²C start-up (SAFETY.md S8) was run first on the unit with the owner, from a
  cold boot.

## The safety-net images

**At a big milestone only** (the owner, 2026-12-07: "reserve those for big milestones"), or when a release changes
how the image starts, restarts, uses memory or the caches (crt0, op1.ld, the crash and watchdog code, the cache
setup), also `scripts/check.sh --all` (everything, changed or not, every module's tests with it) and:
- Four safety-net images, each run from RAM on the unit (`./jimos run
  build/bfin-sim/platform/op1/<image>.ldr`), must bring the unit back by
  themselves into the installed image, within about 15 s. Each must be
  reported by the next boot's `crash:` log lines:

  | Image | What it does | Reported as |
  |---|---|---|
  | `jimos-os-hangtest` | hangs | "no clean restart: hung" |
  | `jimos-os-nmitest` | stops feeding the watchdog | three NMIs counted, then a restart |
  | `jimos-os-crashtest` | a misaligned read | "misaligned data access" |
  | `jimos-os-stalltest` | masks the audio interrupt | "the audio stopped for 2 s" |

  These exercise every way the image restarts with the instruction cache on.
- `jimos-os-bursttest` (E103), from RAM: from 10 s to 30 s it streams through
  SDRAM as hard as the core can. Every `test: burst on` line must show `amgctl
  01F2` and `ppi 00080800` (no underrun), and the picture must not move. Then
  restart the unit (`python3 -I tools/op1_usb.py --reboot`).
  One that doesn't come back leaves the screen black until power is removed.
  That is recoverable (TE-BOOT is untouched), but the release waits.

None of these is ever installed.

## The checklist (SAFETY.md S7)

Before the first JimOS install on a unit, its owner confirms:

1. Holding COM at power-on shows the TE-BOOT menu.
2. Installing a firmware package from that menu works on this unit, and that
   file is at hand: stock `op1_246.op1`, never renamed, or the package the
   unit runs now.
3. The battery is charged and USB is connected.
4. With TE-BOOT's menu showing and USB unplugged, the power switch turns the
   unit off.
5. The unit's panel variant has a script in `panel_sequence.def` (S8),
   confirmed by evidence from the unit itself: the stock firmware's display
   registers read on it (E23). The TE-BOOT menu's look isn't enough
   (E20–E26).
6. The package comes from `build/release/` (S5). When the upload disk
   appears, it holds nothing but the package: no `.KEY` file, ever (S1).
7. The unit's own content (tapes, patches) is backed up. JimOS owns the
   storage area and treats every file in it as its own (ADR 0011).

## Install

1. Hold COM and power on: TE-BOOT's menu.
2. Press 1, "Upload firmware". The OP-1 appears as a USB disk.
3. Copy `JIMOS.OP1` onto it, nothing else, then eject (S5's copy procedure:
   the disk holds nothing but `.fseventsd` first; `cp -X`, `sync`; no `._`
   file left; the copy's SHA-256 equals the release's).
4. TE-BOOT installs it: "Found firmware package...", "Writing firmware...",
   "Done!".
5. Power off, then on without COM.

## What to expect

- **JimOS starts.** The panel shows JimOS's screen. On its first start
  `jimos-os` writes its bundled modules into the storage.
- **USB.** With USB in, it shows up as "JimOS" (1209:0001). `./jimos log
  --target device --once` reads its log; `python3 -I tools/op1_usb.py
  --reboot` with COM held restarts it into TE-BOOT's menu (E34).
- **Black screen.** The panel script stopped, or something earlier failed:
  the panel driver fails closed (S8), playing only a variant it positively
  identifies and sending no frame otherwise. Power off and recover.

## Recover

1. Unplug USB.
2. Power off.
3. Hold COM and power on.
4. Press 1.
5. Copy your firmware package and eject.

With USB in, the power switch does not turn a JimOS image off (E33): USB
powers the unit. Unplug USB first, as above, or hold COM and run `python3 -I
tools/op1_usb.py --reboot` on the computer (the restart request, E34), and
keep holding COM for a few seconds after it (through the restart and INIT's
start). If JimOS comes back instead of TE-BOOT's menu, COM was let go too
soon: send it again.

## Running images without installing them (E45)

With a `jimos-os` installed and USB in, `./jimos run IMAGE.ldr` builds the
image, runs `tools/check_safety.py`, checks its package (S2), then sends it
into RAM and starts it. Nothing is installed: power-cycling returns to
the installed image, and COM still opens TE-BOOT. If a loaded image hangs,
the watchdog restarts the unit into the installed image within about 8
seconds.
