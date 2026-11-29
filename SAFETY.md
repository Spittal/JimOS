# JimOS safety rules

JimOS runs on real hardware that people love and that is no longer made. These
rules exist so that no contributor, human or AI, can turn an OP-1 into a brick.
They are not guidelines. Each one names how it is enforced; a rule that is not
yet enforced by a tool says so, and is enforced by review until it is.

Run every mechanical check with:

```sh
scripts/check.sh
```

CI runs the same script. It must pass before anything merges.

## Why these rules: how the OP-1 boots

1. The chip's **mask boot ROM** (Analog Devices, unchangeable) starts reading TE-BOOT
   from the NAND boot area (blocks 0–1).
2. A short **INIT routine at the start of TE-BOOT** checks COM and the OTP key. With COM
   held (or no key) it lets the ROM load the rest of **TE-BOOT**, which shows its menu.
   Otherwise it sends the ROM straight to the application stored raw in the boot area
   from block 4, decrypting TE's encrypted blocks on the way.
3. **The application** is what JimOS replaces.

(Steps 1–2 as observed in op1emu running ADI's real boot ROM and the stock TE-BOOT,
experiment E6; not yet confirmed on hardware.)

TE-BOOT's COM check runs before any JimOS code. As long as TE-BOOT, the NAND it lives in and the
OTP memory are untouched, a broken JimOS can always be replaced by flashing the stock
firmware from TE-BOOT's menu. Note what that means: the application lives in the same
NAND boot area as TE-BOOT, so installing one writes there (through TE-BOOT's own
upload mode, never through JimOS code: S3). Every rule below protects that escape
route, or the hardware itself. Background: [docs/hardware/boot-chain.md](docs/hardware/boot-chain.md).

## The rules

### S1. Never write OTP memory

OTP (one-time programmable) memory holds the boot key. A write is permanent.

TE-BOOT itself writes OTP when it finds a file whose name contains `.KEY` on its
upload disk (E15). Install instructions must have the user check that the upload
disk holds nothing but the JimOS package.

- Device code must not reference the OTP controller (`0xFFC03600`–`0xFFC036FF`)
  or the boot ROM OTP entry points (`0xEF000018`, `0xEF00001A`, `0xEF00001C`).
- **Enforced by:** `tools/check_safety.py` (source scan of all device code).

### S2. Never modify or replace TE-BOOT

A broken TE-BOOT means desoldering the NAND chip to recover.

How an install can reach TE-BOOT (E15, TE-BOOT v2.30's code and op1emu runs): its
upload mode rewrites TE-BOOT (NAND blocks 0–3) only if the uploaded package
contains `te-boot.ldr` and that file's version differs or the package name
contains `FRC`. The application is written from block 4, after TE-BOOT, so an
install that never runs the updater cannot touch TE-BOOT. Hence:

- **A JimOS package never contains `te-boot.ldr`** (no member of that name, in any
  directory). TE-BOOT's updater then never runs.
- **Package names** are plain 8.3 names ending in `.OP1` and never contain `FRC`,
  `RBT` or `KEY` (TE-BOOT reads `FRC` as "force", `RBT` as "reboot").
- **The application image is at most 8 MiB.** The installer erases 16 MiB from
  block 4 and writes past that into the filesystem without erasing; 8 MiB leaves
  room for bad blocks. (The stock image is 2.1 MB.)
- **Restoring stock** uses TE's own `op1_246.op1`, never renamed: its `te-boot.ldr`
  is the same version, so TE-BOOT skips it.
- No TE-BOOT image, patched or not, is ever stored in this repository.
- **Enforced by:** `tools/check_safety.py` (no `.ldr`, `.op1` or `.key` files
  tracked); `tools/stock_fw.py` (hash-verified extraction). The packaging tool does
  not exist yet. When written it must refuse a package that breaks any point above,
  and pass the emulator gate (S5) by installing the exact package with TE-BOOT's
  own installer in op1emu (patch 0004) and showing NAND blocks 0–3 byte-identical
  before and after.

### S3. No NAND program or erase without a proven driver

A bad write to the boot blocks or the bad-block table is unrecoverable without
chip-off reflashing.

- Device code must not touch the NAND flash controller (`0xFFC03700`–`0xFFC037FF`)
  except in files listed in `NAND_DRIVER_FILES` in `tools/check_safety.py`.
- That list is empty. Adding a file requires: the driver passing its emulator test
  suite, and a review that names this rule.
- **Enforced by:** `tools/check_safety.py`.

### S4. External chips are written only through the allowlist

The power chip sets regulator voltages. The speaker amplifier, the OLED supply and
I/O expander outputs can switch power rails. A wrong value can damage hardware.

- The I²C controller (`0xFFC01400`–`0xFFC014FF`) may be touched only by the guarded
  driver, `platform/op1/twi.c`.
- That driver may only write `(device, register, value)` triples listed in
  [`platform/op1/twi_allowlist.def`](platform/op1/twi_allowlist.def). Every entry
  carries its provenance: the exact observation that TE's own firmware wrote it.
- Any write not in the list is refused at runtime and logged.
- **The audio codec is the one exception to trace-only provenance.** No TE
  firmware we can run configures it (TE-BOOT makes no sound; the stock
  application needs the unit's OTP key to run in op1emu), so its entries cite
  Analog Devices' data sheet for the BF52xC's embedded codec instead of a trace:
  source `DS <document> <revision> p<page>`. It is an audio converter, not a power
  device: the worst outcome of a wrong value is silence, noise or loud output.
  The checker accepts a `DS` source only for the codec's addresses (`0x1A`; `0x1B`
  if the board ties CSB high: data sheet, Software Control Interface), which no
  other chip on the bus uses (E3, op1emu's device list); only for codec registers
  R0–R9 and R15; never with headphone volume above 0 dB; and never powering down
  the codec's oscillator or clock output, which other parts of the board may use.
  Every other device stays trace-only.
- The codec driver writes nothing until the codec acknowledges an address-only
  probe (no data sent). It follows the data sheet's control register sequencing
  (outputs powered up last, the digital core activated after the VMID delay)
  and starts with the DAC muted and the outputs off. Its first hardware run
  keeps the outputs off and only measures the codec's frame clock.
- **Enforced by:** `tools/check_safety.py` (source scan; every allowlist entry
  must have a source, `E<n>` for a trace or `DS ...` within the codec's limits);
  the runtime guard, once written.

### S5. The emulator gate

Every image meant for hardware first boots through the real TE-BOOT in op1emu.

- The future packaging and flashing tools must refuse an image unless a passing
  emulator gate record exists for its exact SHA-256.
- No tool in this repository writes to a device today.
- **Enforced by:** review, until the gate tool exists. `tools/check_safety.py`
  rejects code that addresses device volumes (`/Volumes/`) outside `tools/device/`.

### S6. Teenage Engineering's material stays local

You own your OP-1 and your copy of its firmware; nobody else can receive them from
this project.

- TE firmware, assets, samples, NAND images and OTP dumps live only under `local/`
  (git-ignored).
- **Enforced by:** `.gitignore`; `tools/check_safety.py` (forbidden file types and
  OTP-sized binaries).

### S8. The panel controller is written only from a recorded sequence

The OLED panel's controller has registers that look like its own power supply
(docs/hardware/display.md). A wrong value there could damage the panel.

- The panel's controller bus (GPIO ports F and G, `0xFFC00700`–`0xFFC0074F`
  and `0xFFC01500`–`0xFFC0154F`) and the pin function and multiplexing
  registers (`0xFFC03200`–`0xFFC032FF`) may be touched only by files listed in
  `PANEL_DRIVER_FILES` in `tools/check_safety.py`: the guarded panel driver,
  `platform/op1/panel.c`.
- That driver may only play the bus scripts in
  [`platform/op1/panel_sequence.def`](platform/op1/panel_sequence.def), in
  their order: every word TE-BOOT put on the panel's bus, every read, every
  pause, the pin set-up, the hand-over to the PPI and the command it sent
  before each frame, generated from a pin-level trace of TE-BOOT
  (`tools/panel_script.py`), each step with its provenance. It replays
  traffic, not an interpretation of it, and never waits less than TE-BOOT
  did: the power-up is staged.
- It preserves every pin it does not drive (PG14 is set by TE-BOOT's INIT
  before an application runs).
- A script is one panel variant's, from TE-BOOT's trace for that variant.
  TE-BOOT probes the panel and takes another path for each variant; the
  driver starts with the DEFAULT script and applies TE-BOOT's own tests to
  the same probe answers (found by varying the emulated panel's answers, E17).
  Where a probe names another variant, it continues in that variant's script
  only if both scripts are the same up to and including that probe; if there
  is no such script, it stops there, having sent only what TE-BOOT sends every
  variant up to that point.
- No frame is sent unless a whole script has played. Streaming pixels through
  the PPI and its DMA channel, after the script's hand-over and its per-frame
  command, is otherwise not covered: it writes no controller register.
- Before a hardware run, the unit's panel variant is confirmed to be one with
  a script, by comparing its TE-BOOT menu with TE-BOOT's in op1emu for each
  variant (docs/hardware/display.md).
- **Enforced by:** `tools/check_safety.py` (source scan; every step well
  formed, with a `P<n>` source, no bus traffic before the pin set-up, no pause
  over a second, every I²C step in the S4 allowlist, a command's parameters
  closed, nothing after the hand-over but one per-frame command, each
  variant's script the DEFAULT one's up to the probe that names it);
  `scripts/emu-panel-check.sh` (the image's traffic on both buses equals
  TE-BOOT's for each variant with a script, frames included, and for each
  other variant stops where TE-BOOT's path for it begins and sends no frame);
  review of the driver.

### S7. The first-flash checklist (human)

Before the first JimOS flash on any unit, the owner confirms:

1. Holding COM at power-on shows the TE-BOOT menu.
2. Flashing stock `op1_246.op1` from that menu works on this unit.
3. The battery is charged and USB is connected.

## Changing these rules

Changes to this file, `tools/check_safety.py`, `platform/op1/twi_allowlist.def` or
`platform/op1/panel_sequence.def`
need a dedicated pull request that explains the change and its evidence.
