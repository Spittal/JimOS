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

   The same file is also in the YAFFS2 filesystem as `/yaffs2/OP1_vdk.ldr`
   (TE-BOOT's strings name it), but nothing reads it at boot; what it is for
   is open.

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
no signature). What remains:

1. **How the upload mode writes block 4.** TE-BOOT's "Upload firmware"
   installs `.op1` packages; whether it writes a plaintext image as is,
   encrypts or signs anything, or refuses it, is unknown. This is the path
   every install would take.
2. **ECC on the real chip.** The boot area's ECC format here is op1emu's
   model of the NAND controller, which ADI's boot ROM accepts; not checked
   against hardware.
3. **What else INIT sets up** before the jump (PLL, SDRAM): not fully read.
4. **OTP-dependent behaviour.** The emulator's key is made up. Anything the
   chain does with the real key can only be seen on a real unit, whose OTP
   this project never reads or writes (SAFETY.md S1).

The escape route holds in the emulator: COM is checked by INIT before
block 4 is read, so no application can stop TE-BOOT's menu from appearing.

## Sources

- [ADSP-BF52x datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/ADSP-BF522_BF523_BF524_BF525_BF526_BF527.pdf)
- [TE: te-boot guide](https://teenage.engineering/guides/op-1/original/te-boot)
- [iFixit: OP-1 won't reach TE-Boot](https://www.ifixit.com/Answers/View/436861/OP-1+will+not+boot+to+TE-Boot+screen+after+holding+COM+before+power+up)
- op1rescue (chip-off NAND recovery), op1-sdk `docs/internals.md`
