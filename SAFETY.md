# JimOS safety rules

JimOS runs on real hardware that people love and that is no longer made. These
rules exist so that no contributor, human or AI, can turn an OP-1 into a brick.
They are not guidelines. Each one names how it is enforced; a rule that is not
yet enforced by a tool says so, and is enforced by review until it is.

**The golden rule** (the owner's words, 2026-11-30): *we need to not brick the
device, and we need to allow for reversal with TE-BOOT.* Every rule below
serves it. When a rule is unclear, or a case isn't covered, choose what keeps
TE-BOOT reachable and the stock firmware installable, and ask the owner.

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
  tracked); `tools/stock_fw.py` (hash-verified extraction); `tools/mkpkg.py`, the
  packaging tool, which refuses a package that breaks any point above (one member,
  `OP1_vdk.ldr`; the name; the sizes; and an image with no block TE-BOOT's INIT
  would decrypt with the unit's key); the emulator gate (S5), which installs the
  exact package with TE-BOOT's own installer in op1emu (patch 0004) and shows NAND
  blocks 0–3 byte-identical before and after, spare bytes included.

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
  Observation is normally a trace of TE's firmware running. One entry instead
  cites a static reading of the stock application's code, by the owner's
  approval of 2026-11-30: `0x27 0x0A 0x20`, expander 0x27's single output GP5
  driven high. The stock application does this at every start, just before
  its audio set-up, and TE-BOOT holds the pin low (E44). A second, by the
  owner's approval of 2026-12-01: `0x09 0x01 0xFE`, the power manager's
  (LTC3576) register 1.
  - Per its data sheet, that value keeps regulator 3 at its power-on voltage,
    sets the I²C enables of regulators 1–3, and leaves USB on-the-go power
    off.
  - The stock application writes it at every start, before plugins load
    (its start-up function and setter, read statically).
  - On the test unit its copy of the register read 0xFE, with the register
    number confirmed (E52, E54). TE-BOOT never writes register 1.

  A further entry of this kind needs the owner's approval too, documented in
  the experiment log.
- Any write not in the list is refused at runtime and logged.
- The driver reads only what [`platform/op1/twi_reads.def`](platform/op1/twi_reads.def)
  lists, as `(device, register, bytes)`. A read sends the register address
  alone, then reads one or two bytes, and changes no setting. Anything else is
  refused, as unlisted writes are. The list may hold only:
  - the codec's register 0 (two bytes), the board check TE-BOOT and INIT make
    (E24, E25);
  - **the owner's approval, 2026-11-30:** registers 0x00–0x14 of expanders
    0x20 and 0x22–0x26, and register 0x0C of 0x27. These are the registers
    TE-BOOT reads at boot (E3) and its key handler's GPIO read (E33), with the
    B half of each A/B pair. Reading an expander's GPIO or INTCAP clears its
    pending interrupt, as TE's own key handler does.

  - **the owner's approval, 2026-11-30 (E46):** register 0x01 (one byte) of
    device 0x4A, which the stock application configures as its audio codec
    on some boards (E44), to see whether this board has it.

  Every entry cites its source: `E<n>`, or `E<n> pair` for the B half. Nothing
  else on the bus is read, the power manager (0x09) included, until a
  further approval with provenance.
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
  must have a source, `E<n>` for a trace or `DS ...` within the codec's limits;
  every read entry within the devices and registers above, 1 or 2 bytes, with
  a trace source); the guarded driver at runtime (`platform/op1/twi.c` refuses
  any write or read not listed).

### S5. The emulator gate

Every image meant for hardware first boots through the real TE-BOOT in op1emu.

- The gate is `scripts/emu-gate.sh <package>`: TE-BOOT's installer installs the
  exact package on a NAND laid out as a unit's (stock TE-BOOT and application),
  blocks 0–3 must be unchanged and the image written as is, and the boot ROM
  then boots it for every panel variant, whose traffic must pass S8's checks
  (`emu-panel-lib.sh`). Only then is a record written: `build/gate/<package
  SHA-256>.json`.
- `tools/mkpkg.py release` refuses a package unless a passing gate record exists
  for its exact SHA-256; only released packages (`build/release/`) go to
  hardware, and only after the first-flash checklist (S7).
- No tool in this repository writes to a device. Copying a released package to
  TE-BOOT's upload disk is done by hand.
- **One exception: the restart request** (the owner's decision, 2026-11-30,
  E34). `tools/op1_usb.py --reboot` sends a running JimOS image one USB
  vendor request with no data (host to device, request 2, value 0x7E57),
  which the image answers by restarting the processor through its watchdog,
  so the owner can reach TE-BOOT (COM held) while USB powers the unit and
  the power switch does not turn it off (E33). It writes nothing the device
  stores and carries no data; only images that handle it act on it.
- **Developer commands** (the owner's decision, 2026-11-30;
  docs/plans/m3-hardware-baseline.md). Besides the restart request,
  `tools/jimos` may send a running JimOS image three kinds of developer
  command over USB: an image to run from RAM, a module to load into RAM,
  and input events (keys, encoders). The receiving code is part of the
  installed image, which passed this gate. Limits:
  - The receiver writes only SDRAM and L1 (L1 through memory DMA). It never
    writes NAND, OTP or an I²C register, and nothing it receives persists:
    the next power-on runs the installed image, and COM still opens TE-BOOT.
  - An image run from RAM is built by this repository with the same rules
    compiled in (the S4 allowlist, the S8 panel script, no NAND or OTP
    code: `tools/check_safety.py`). It passes the gate's boot and panel
    checks in op1emu before it is sent (no install, so no NAND check). The
    tool refuses an image without a passing record for its exact SHA-256.
  - A module runs with the core's I²C, NAND and OTP access out of its reach:
    it can only call the core's exported API, which has no such calls.
  - The command and data go only to a device answering as JimOS
    (1209:0001); never to TE-BOOT, the stock firmware or a disk.
- **Enforced by:** `tools/mkpkg.py`, `scripts/emu-gate.sh`, `tools/emu_gate.py`;
  review. `tools/check_safety.py` rejects code that addresses device volumes
  (`/Volumes/`) outside `tools/device/`.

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
  and `0xFFC01500`–`0xFFC0154F`), GPIO port H (`0xFFC01700`–`0xFFC0174F`:
  TE-BOOT drives PH9 low as the panel's first power-up step, E19), the SPI
  controller (`0xFFC00500`–`0xFFC005FF`: the Samsung panel's set-up, E25) and
  the pin function and multiplexing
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
- First, as TE-BOOT, the driver reads the codec's register 0 (S4). Nonzero, as
  on a BF524C board: the SAMSUNG script, TE-BOOT's path for the
  SPI-configured, RGB-streamed Samsung panel (E24, E25). Its SPI packets are
  only Samsung index (0x70) or data (0x72) packets from the trace. Zero, or a
  failed read: the parallel-bus family, as below.
- A script is one panel variant's, from TE-BOOT's trace for that variant.
  TE-BOOT probes the panel and takes another path for each variant; the
  driver starts with the DEFAULT script and applies TE-BOOT's own tests to
  the same probe answers (found by varying the emulated panel's answers, E17),
  sampling each word as TE-BOOT does, while the read strobe is low. **It fails
  closed:** past the probe where TE-BOOT's paths part, it continues only in the
  script of a variant the answers positively identify, and only if both
  scripts are the same up to and including that probe. Any other answer stops
  it there, having sent only what TE-BOOT sends every variant up to that
  point. The default panel has no positive test (its real answers are
  unknown), so today only variant A goes on.
- **Owner-confirmed images.** An image built for a unit whose owner confirmed
  its panel variant (S7 item 5) may continue in that variant's script where
  the decision probe identifies nothing (`jim_op1_panel_init`'s `confirmed`;
  today only `'A'`), so that it can show what the probe read. It still sends
  nothing but TE-BOOT's traffic for that variant, still stops where a probe
  positively names another variant, and goes only to the confirming owner's
  unit. Its gate is `scripts/emu-gate.sh --confirmed A`, and its record and
  release say so. An image confirmed for the Samsung panel ('S') plays the
  SAMSUNG script when the codec read fails, and sends nothing to the panel
  when the codec answers 0 (`--confirmed S`). (E19: on the first hardware run,
  answers read after the strobe rose were empty, "not A" was taken as
  "default", and the default script ran on an A panel.)
- No frame is sent unless a whole script has played. Streaming pixels through
  the PPI and its DMA channel, after the script's hand-over and its per-frame
  command, is otherwise not covered: it writes no controller register. A
  frame may also be written by the CPU over the bus, for diagnostics: the
  script's frame command, then the pixel data with register select high, as
  the script's own memory clear writes it (`jim_op1_panel_frame_gpio`).
- Before a hardware run, the unit's panel variant is confirmed to be one with
  a script, by evidence from the unit itself: the stock firmware's display
  registers read on it (E23). The TE-BOOT menu comparison is not enough:
  variant A's and the Samsung panel's menus look alike, and that comparison
  was wrong for the test unit (E20-E26).
- **One pin setting is not TE-BOOT's: the stock firmware's audio pins** (the
  owner's approval, 2026-11-30, E43). TE-BOOT makes no sound, so it never
  hands SPORT0's pins to the codec. On the Samsung path only, after the panel
  script, `panel.c` (`jim_op1_panel_audio_pins`) sets port G as the stock
  firmware leaves it while it drives this same panel and its audio, read on
  the test unit (E23): `PORTG_MUX` 0x0550, then `PORTG_FER` 0x8FFC. That is
  PG7–PG10 and PG15 handed to peripherals beyond TE-BOOT's setting. Exactly
  these values. The compare accepts them only on the Samsung path, only as
  these stores and final values.
- **And one pin driven: PG1, high** (the owner's approval, 2026-12-01,
  E52). On this same Samsung unit, the stock firmware's power code (one
  function, at 0x0193EE7C, beside `pwr::gauge_init`) makes PG1 a GPIO, clears
  it, makes it an output and sets it high, at every start. Nothing in its
  readable code drives it low. TE-BOOT never touches it, and the panel driver
  doesn't use it. It is likely the audio section's power or clock enable
  (E52). On the Samsung path only, after the audio pins,
  `jim_op1_panel_audio_power` does the same: `PORTGIO_CLEAR` bit 1,
  `PORTGIO_DIR` bit 1 set, `PORTGIO_SET` bit 1. Nothing else on port G
  changes, and PG1 is never driven low afterwards. The compare checks port
  G's final directions (`PORTGIO_DIR`), whenever they were written: TE-BOOT's
  exactly, plus PG1 on the Samsung path only.
- **And one power-manager write: `0x09 0x01 0xFE`** (S4's second static
  entry, the owner's approval, 2026-12-01, E54). On the Samsung path only,
  after the panel's script, before the codec's set-up, as the stock firmware
  enables its regulators. The compare accepts exactly this write, at most
  once, on that path only. Every other write to 0x09 is still compared with
  TE-BOOT's.
- **One display timing value is not TE-BOOT's: `PPI_DELAY` 0 instead of 29**
  on the Samsung panel (E32, E33; the owner's decision, 2026-11-30). With
  TE-BOOT's 29 the panel shows, for its first 30 rows, the PPI's held last
  sample, and only 130 rows of the frame (E32: the panel shows the first 160
  PPI clocks after the line sync; the data starts 30 clocks in). The delay
  is when the processor's PPI puts each line's samples out after its line
  sync: it writes no panel register and changes no supply, reset, SPI or
  I²C step. The compare (`tools/panel_script.py display`) expects exactly
  this value in place of TE-BOOT's, and nothing else different.
- **Enforced by:** `tools/check_safety.py` (source scan; every step well
  formed, with a `P<n>` source, no bus traffic before the pin set-up, no pause
  over a second, every I²C step in the S4 allowlist, a command's parameters
  closed, nothing after the hand-over but one per-frame command, each
  variant's script the DEFAULT one's up to the probe that names it);
  `scripts/emu-panel-check.sh` (in op1emu with a panel that releases the bus
  when the read strobe rises, patch 0009: the image's traffic on both buses
  equals TE-BOOT's for each variant it identifies, on I²C counting only the
  panel's devices, the power manager (0x09) and expander 0x20 (the owner's
  decision, 2026-11-30: writes to other devices, such as the key expanders,
  the amplifier and the codec, are S4's to police and may come at any time), frames included, and its
  timer, PPI and DMA values equal TE-BOOT's, but `PPI_DELAY` above, and its pin
  functions TE-BOOT's, but the stock audio pins above on the Samsung path; for every other variant it stops
  where TE-BOOT's paths part and sends no frame; an owner-confirmed image
  plays exactly A's traffic also when the probe reads nothing, and stops on
  B; on the Samsung panel, the codec answering as a BF524C's, every I²C write,
  SPI packet and timer, PPI and DMA value equals TE-BOOT's); review of the
  driver.

### S7. The first-flash checklist (human)

Before the first JimOS flash on any unit, the owner confirms:

1. Holding COM at power-on shows the TE-BOOT menu.
2. Flashing stock `op1_246.op1` (or the package the unit runs now, such as an
   Opus one) from that menu works on this unit, and that file is at hand.
3. The battery is charged and USB is connected.
4. With TE-BOOT's menu showing and USB unplugged, the power switch turns the
   unit off. A JimOS image may not handle the switch; the way back to TE-BOOT
   is a power cycle with COM held.
5. The unit's panel variant has a script in `panel_sequence.def` (S8), by
   comparing its TE-BOOT menu with the emulated ones (docs/hardware/display.md).
6. The package is from `build/release/` (gate passed, S5), and the upload disk
   holds nothing but it (S1).
7. The unit's own content (tapes, synth and drum patches) is backed up.

The procedure: [docs/first-flash.md](docs/first-flash.md).

## Changing these rules

Changes to this file, `tools/check_safety.py`, `platform/op1/twi_allowlist.def` or
`platform/op1/panel_sequence.def`
need a dedicated pull request that explains the change and its evidence.
