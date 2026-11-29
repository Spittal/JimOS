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

- Device code must not reference the OTP controller (`0xFFC03600`–`0xFFC036FF`)
  or the boot ROM OTP entry points (`0xEF000018`, `0xEF00001A`, `0xEF00001C`).
- **Enforced by:** `tools/check_safety.py` (source scan of all device code).

### S2. Never modify or replace TE-BOOT

A broken TE-BOOT means desoldering the NAND chip to recover.

- Any hardware package must contain the stock `te-boot.ldr`, byte-identical,
  verified against the SHA-256 in `tools/stock_fw.py`.
- No TE-BOOT image, patched or not, is ever stored in this repository.
- **Enforced by:** `tools/check_safety.py` (no `.ldr` or `.op1` files tracked);
  `tools/stock_fw.py` (hash-verified extraction). The packaging tool does not exist
  yet; when written it must take TE-BOOT only from `tools/stock_fw.py`.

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
  driver, `platform/op1/twi.c` (not yet written).
- That driver may only write `(device, register, value)` triples listed in
  [`platform/op1/twi_allowlist.def`](platform/op1/twi_allowlist.def). Every entry
  carries its provenance: the exact observation that TE's own firmware wrote it.
- Any write not in the list is refused at runtime and logged.
- **Enforced by:** `tools/check_safety.py` (source scan, and every allowlist entry
  must have a non-empty source); the runtime guard, once written.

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
  `platform/op1/panel.c` (not yet written).
- That driver may only send the steps listed in
  [`platform/op1/panel_sequence.def`](platform/op1/panel_sequence.def), in
  their order, each with its provenance: the exact observation that TE's own
  firmware sent it. Ordered because the power-up is staged.
- Streaming pixels through the PPI and its DMA channel is not covered: it
  writes no controller register.
- **Enforced by:** `tools/check_safety.py` (source scan, and every sequence step
  must be well formed and have a non-empty source); review of the driver,
  once written.

### S7. The first-flash checklist (human)

Before the first JimOS flash on any unit, the owner confirms:

1. Holding COM at power-on shows the TE-BOOT menu.
2. Flashing stock `op1_246.op1` from that menu works on this unit.
3. The battery is charged and USB is connected.

## Changing these rules

Changes to this file, `tools/check_safety.py`, `platform/op1/twi_allowlist.def` or
`platform/op1/panel_sequence.def`
need a dedicated pull request that explains the change and its evidence.
