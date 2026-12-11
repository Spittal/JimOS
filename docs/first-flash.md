# The first flash: running a JimOS image on an OP-1

This is the procedure for SAFETY.md S7. It installs the hello image
(`platform/op1/src/hello.c`), which only does this:

- brings up the panel with TE-BOOT's own traffic (S8);
- shows a test screen;
- renders audio in memory to check the engine (the hash);
- then idles.

It makes no sound and writes no NAND, OTP or codec register. Its only I²C
writes are the panel's, from the allowlist (S4).

## Why the escape route holds

TE-BOOT lives in NAND blocks 0–3. Holding COM at power-on starts it before
anything in block 4, where the application goes, is read (E6). The JimOS
package has no `te-boot.ldr`, so TE-BOOT's installer never rewrites itself
(S2). The emulator gate shows that for the exact package (S5).

Whatever the image does, these two steps bring back the menu, from which the
stock firmware installs again:

1. Power off.
2. Power on with COM held.

## Diagnostic images

When a hardware run shows less than expected, a diagnostic image shows what
one part of the hardware did, on the screen. Each is gated and released like
any package, and installed the same way:

| Package | Image | Shows |
|---|---|---|
| `PANELDG.OP1` | `jimos-diag-panel` (E20-E26) | For a unit whose owner confirmed the Samsung panel (by E23's register snapshot). Draws its screen, then plays the panel script chosen by the codec, as TE-BOOT does; the Samsung panel's video shows the screen from its start. Shows the codec's answer, whether the codec ("ID BY CODEC") or the owner's word chose the script, the steps played, the PLL registers, and the colour bars. `--confirmed S` |
| `SLOWDG.OP1` | `jimos-diag-slow` (E28) | The same as `PANELDG.OP1` in slow motion: 8 s more at each of the script's nine pauses, so a stopwatch shows which step changes the screen. `--confirmed S`, gated with `JIM_GATE_RUN_MS=90000` |
| `CODECDG.OP1` | `jimos-diag-codec` (E29) | The codec's answer, told by the panel: it lights about 10 s after power-on if the codec answered nonzero (TE-BOOT's Samsung board), about 30 s if the read failed, never if it answered 0. `--confirmed S`, gated with `JIM_GATE_RUN_MS=40000` |
| `USBDG.OP1` | `jimos-diag-usb` (E30) | `PANELDG.OP1`, then a report over the USB port: the OP-1 enumerates as "JimOS diagnostics" (1209:0001), its serial number, configuration and interface strings holding the codec's answer, the script and steps played, what the SPI controller received, and the PLL. Read with `system_profiler SPUSBDataType` (macOS) or `tools/usbip_read.py` (op1emu). `--confirmed S` |
| `RULERDG.OP1` | `jimos-diag-ruler` (E31) | `USBDG.OP1` drawing a ruler over the whole 334 x 240 video frame instead of text: grid every 10 pixels, x labelled in yellow, y in cyan, the frame outside JimOS's 320 x 160 window tinted (x 320-333 blue, y 160-239 red). A photo tells which part of the frame the panel shows. `--confirmed S` |
| `RULER2.OP1` | `jimos-diag-ruler` (E32) | The ruler with sawteeth (a tooth's length is the pixel's last digit): the panel's window to the pixel. `--confirmed S` |
| `RULER3.OP1` | `jimos-diag-ruler` (E33) | The ruler with `PPI_DELAY` 0 (S8: the panel's 160 rows), and the GPIO pins live over USB: `python3 -I tools/op1_usb.py --watch 60` while moving the power switch. `--confirmed S` |
| `RULER4.OP1` | `jimos-diag-ruler` (E34) | `RULER3.OP1` with the restart request: hold COM and run `python3 -I tools/op1_usb.py --reboot` for TE-BOOT's menu while USB powers the unit. `--confirmed S` |

```sh
python3 -I tools/mkpkg.py build build/bfin-sim/platform/op1/jimos-diag-panel.ldr build/pkg/PANELDG.OP1
scripts/emu-gate.sh --confirmed S build/pkg/PANELDG.OP1
python3 -I tools/mkpkg.py release build/pkg/PANELDG.OP1
```

## Build, gate, release

```sh
cmake --build --preset bfin-sim
python3 -I tools/mkpkg.py build build/bfin-sim/platform/op1/jimos-emu-hello.ldr build/pkg/JIMOS.OP1
scripts/emu-gate.sh build/pkg/JIMOS.OP1
python3 -I tools/mkpkg.py release build/pkg/JIMOS.OP1
```

`release` refuses without a passing gate record for the package's exact
SHA-256. Only `build/release/JIMOS.OP1` goes to the OP-1.

**Versions** (the owner, 2026-12-07): each firmware image is a 0.1.x version, from 0.1.0 (SOUND32). Bump
`JIM_OS_VERSION` (`core/os/include/jim/os.h`; the unit shows it and logs it at start; USB names the device plain "JimOS",
never with it: 2026-12-11) for every image made for the owner, and name its package `JIMOS-0.1.x.OP1` (TE-BOOT matches `.OP1` in the 8.3
short name, so any name works that has no `RBT` or `FRC` in it). Only the ones the owner picks become GitHub
releases (tag `v0.1.x`, the package attached).

**Before a release, from the release commit (E95):**
- `scripts/check.sh --device` passes, and the image runs from RAM (a dry run: mounted, the setup restored, 0 late,
  no warning; what changed, tried on the unit).
- The emulator gate passes (`mkpkg.py release` refuses without it).

**At a big milestone only** (the owner, 2026-12-07: "reserve those for big milestones"), or when a release changes
how the image starts, restarts, uses memory or the caches (crt0, op1.ld, the crash and watchdog code, the cache
setup), also `scripts/check.sh --device --full` and:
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

## The checklist (SAFETY.md S7)

1. Holding COM at power-on shows the TE-BOOT menu.
2. Installing your current firmware package from that menu works on this
   unit, and that file is at hand: stock `op1_246.op1`, never renamed, or
   the package you run now (for example Opus).
3. The battery is charged and USB is connected.
4. With TE-BOOT's menu showing and USB unplugged, the power switch turns the
   unit off.
5. The panel variant has a script. Compare the TE-BOOT menu with
   `local/panel-analysis/teboot-menu-variants.png` (display.md).
6. The package comes from `build/release/`. When the upload disk appears, it
   holds nothing but `JIMOS.OP1`: no `.KEY` file, ever (S1).
7. Your tapes, synth and drum patches are backed up.

### The test unit (2026-11-29)

| Item | Status |
|---|---|
| 1. COM shows TE-BOOT | yes: TE-BOOT v2.30's menu (photo) |
| 2. Reinstalling works, file at hand | yes: the owner has installed from TE-BOOT before and has the package the unit runs (Opus 2) |
| 3. Battery and USB | at flash time |
| 4. The power switch | yes: it turns the unit off from TE-BOOT's menu on battery |
| 5. Panel variant | A, compared by eye; a script exists |
| 6. Released package, alone on the disk | at flash time |
| 7. Content backed up | at flash time |

Item 4 also hints at how the switch works. In op1emu, TE-BOOT's menu reads no
port F or G pin and makes no I²C transfer (E16's traces; port H and
interrupts were not traced). So the switch most likely cuts power in hardware,
and a JimOS image is switched off the same way. *inferred (owner's test and
the traces); the first flash confirms it*

## Install

1. Hold COM and power on: TE-BOOT's menu.
2. Press 1, "Upload firmware". The OP-1 appears as a USB disk.
3. Copy `JIMOS.OP1` onto it, nothing else, then eject.
4. TE-BOOT installs it: "Found firmware package...", "Writing firmware...",
   "Done!".
5. Power off, then on without COM.

## What to expect

- **Test screen.** "JIMOS" in white, the panel script played ("S" on the
  Samsung panel, "A" on variant A), a hash in green (`327F3EA7`), a cycle
  count in cyan, then eight colour bars: white, yellow, cyan, green, magenta,
  red, blue, black. The screen's edges, one pixel each: left yellow, right
  magenta, top cyan, bottom green (all four show if the drawing window is
  the panel's, E35).
- **USB.** With USB in, it shows up as "JimOS" (1209:0001), serial "SS
  327F3EA7". `python3 -I tools/op1_usb.py --reboot` with COM held restarts it
  into TE-BOOT's menu (E34).
- **Wrong colours.** Wrong colours but the right layout mean variant A's byte
  order is the other way round (display.md, open). Note what you see; it is
  harmless.
- **Black screen.** The panel script stopped, or something earlier failed.
  Power off and recover.
- **Leave it running only briefly.** The image does nothing more after the
  screen. The panel is an OLED, so don't leave a still picture on for long.

## Recover

1. Unplug USB.
2. Power off.
3. Hold COM and power on.
4. Press 1.
5. Copy your firmware package and eject.

With USB in, the power switch does not turn a JimOS image off (E33): USB
powers the unit. Unplug USB first, as above, or, with an image that answers
the restart request (`RULER4.OP1` and later, E34), hold COM and run
`python3 -I tools/op1_usb.py --reboot` on the computer, and keep holding COM
for a few seconds after it (through the restart and INIT's start). If JimOS
comes back instead of TE-BOOT's menu, COM was let go too soon: send it again.

## Running images without installing them (E45)

With `BASE.OP1`, or any later `jimos-os`, installed and USB in, `./jimos run
IMAGE.ldr` sends a gated image into RAM and starts it. Nothing is installed:
power-cycling returns to the installed image, and COM still opens TE-BOOT.
If a loaded image hangs, the watchdog restarts the unit into the installed
image within about 8 seconds.

## What is not known before the first run

- Whether the real NAND controller's ECC matches op1emu's model. TE-BOOT
  writes it with the controller's own ECC, as for TE's images.
- How the real panel answers the status reads.
- Variant A's byte order.

Nothing here has run on hardware yet. Log the first run as an experiment.
