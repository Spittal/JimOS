# Boot chain and recovery

Confidence labels: **verified** (we observed it), **documented** (vendor or
well-sourced community docs), **inferred** (our reasoning; treat with care).

## Stages

1. **Mask boot ROM** (Analog Devices, inside the chip, unchangeable). The BF52x
   supports several boot sources selected by BMODE pins, including NAND, UART and
   OTP. The OP-1 boots from NAND. *documented (ADSP-BF52x datasheet)*
2. **TE-BOOT v2.30**, in the NAND boot area, blocks 0–1. Its first DXE ends
   with an **INIT block** the boot ROM runs before loading anything else. It
   reads the OTP key pages (`0xD8`, `0xD0`) and the COM key (I/O expander
   0x25, pin 12, active low):

   | OTP key | COM held | Boots |
   |---|---|---|
   | present | no | the application, block 4 |
   | present | yes | TE-BOOT's menu |
   | absent | no | TE-BOOT's menu |
   | absent | yes | the application, block 4 |

   The menu: "1. Upload firmware", "shift + 2. Motherboard test", "shift + 3.
   Function test", "7. Factory reset", "8. Format drive", and a device id
   line. *verified in op1emu (E2, E6); the table is emulator evidence, with a
   made-up OTP key*
3. **The application**, an LDR stream stored raw in the NAND boot area from
   block 4 (the stock image reaches block 20), loaded by the boot ROM. Before
   jumping there the INIT routine installs a block callback that
   XTEA-decrypts (32 rounds, key from OTP) the blocks flagged
   `CALLBACK|INDIRECT`: TE's L1 blocks. Plaintext blocks are loaded as they
   are. *verified in op1emu (E6): a plaintext JimOS image at block 4 runs
   bit-exact. Not yet on hardware.*

   The same file is also in the YAFFS2 filesystem as `/yaffs2/OP1_vdk.ldr`:
   TE-BOOT's installer unpacks the whole package there and writes the boot
   area from that copy, which it leaves behind. Nothing reads it at boot.
   *verified in op1emu (E15)*

## Installing: TE-BOOT's upload mode

From the menu, "1. Upload firmware" exposes a RAM disk over USB. After
eject, TE-BOOT installs the first `*.OP1` file on it (E15, static analysis
and op1emu):

1. Checks the package's CRC-32; a bad one aborts before anything is written.
2. Unpacks every tar member (GNU format required) into YAFFS2 under
   `/yaffs2/`.
3. `te-boot.ldr` in the package: rewrites TE-BOOT (blocks 0-3) only if its
   `te_boot_version:` is not the string `2.30`, or the file name contains
   `FRC`, and the version is ≥ 2.3. Copies the unit's test results and
   gamma calibration into it. Absent: TE-BOOT is not touched at all.
4. `OP1_vdk.ldr`: erases blocks 4-131 and writes the file raw from block 4,
   with ECC, reading back every page. No check of its content, no
   encryption: a plaintext image is written as is. *In op1emu, our image
   installed this way boots bit-exact.*

A file whose short name contains `.KEY` takes another path that **writes
OTP** (page `0xDF`, then key pages): it must never be on the upload disk.

JimOS replaces stage 3 only.

## Why a broken JimOS is recoverable

TE-BOOT runs before the application, and the COM check happens in TE-BOOT. A
JimOS image that crashes or hangs cannot prevent reaching the menu, from which
the stock `op1_246.op1` can be flashed. The op1-sdk project relies on this:
"te-boot is never touched, so restoring always works." *documented*

That holds only while TE-BOOT, the NAND it lives in, and OTP are untouched:
hence [SAFETY.md](../../SAFETY.md) rules S1–S3.

## What cannot be recovered without hardware work

- **USB failure in TE-BOOT.** Every reported unrecoverable OP-1 we found is a
  unit that reaches TE-BOOT but is not seen by any computer; these look like
  hardware or connector faults. *documented (iFixit, op1rescue)*
- **Corrupted NAND boot area.** Recovery means desoldering the BGA NAND and
  reprogramming it (op1rescue did this). *documented*
- **No public JTAG or UART recovery procedure** for the OP-1 is known. The chip
  supports UART boot, but nobody has documented whether the BMODE pins are
  reachable. *inferred*

## Open questions before hardware

E6 answered the first one in the emulator: the stock boot chain runs a
plaintext image we built from block 4, and no check rejects it (no trailer,
no signature). E15 answered the second: TE-BOOT's upload mode writes a
plaintext `OP1_vdk.ldr` to block 4 as is, checking only the package's
CRC-32 and tar format, and op1emu boots the result. What remains:

1. **ECC on the real chip.** The boot area's ECC format here is op1emu's
   model of the NAND controller, which ADI's boot ROM accepts; TE-BOOT's
   writer uses the controller's own ECC in the same layout (E15), so a
   mismatch would hit TE's own images too, but it is not checked against
   hardware.
2. **The upload path's USB and directory scan** ran only as code read
   (E15 skipped them with an emulator hook): FRC/RBT/KEY matching on the
   8.3 short name is inferred from the data layout.
3. **What else INIT sets up** before the jump (PLL, SDRAM): not fully read.
4. **OTP-dependent behaviour.** The emulator's key is made up. Anything the
   chain does with the real key can only be seen on a real unit, whose OTP
   this project never reads or writes (SAFETY.md S1).
5. **Per-unit TE-BOOT.** A unit's stored TE-BOOT probably carries its own
   test results and gamma calibration, so it is likely not byte-identical
   to `te-boot.ldr` (E15, inferred). SAFETY.md S2 has every package carry
   the stock `te-boot.ldr`; TE-BOOT then skips it unless the file name
   contains `FRC`. A package without it never reaches the TE-BOOT updater;
   whether S2 should say that instead is for a SAFETY.md change.
6. **The stock application's own flasher.** It contains the same
   unpacker, TE-BOOT updater and boot-block writer; when it runs them is
   unknown.

The escape route holds in the emulator: COM is checked by INIT before
block 4 is read, so no application can stop TE-BOOT's menu from appearing.

## Sources

- [ADSP-BF52x datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/ADSP-BF522_BF523_BF524_BF525_BF526_BF527.pdf)
- [TE: te-boot guide](https://teenage.engineering/guides/op-1/original/te-boot)
- [iFixit: OP-1 won't reach TE-Boot](https://www.ifixit.com/Answers/View/436861/OP-1+will+not+boot+to+TE-Boot+screen+after+holding+COM+before+power+up)
- op1rescue (chip-off NAND recovery), op1-sdk `docs/internals.md`
