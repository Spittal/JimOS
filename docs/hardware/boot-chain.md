# Boot chain and recovery

Confidence labels: **verified** (we observed it), **documented** (vendor or
well-sourced community docs), **inferred** (our reasoning; treat with care).

## Stages

1. **Mask boot ROM** (Analog Devices, inside the chip, unchangeable). The BF52x
   supports several boot sources selected by BMODE pins, including NAND, UART and
   OTP. The OP-1 boots from NAND. *documented (ADSP-BF52x datasheet)*
2. **TE-BOOT v2.30**, loaded from NAND. Holding COM at power-on shows its menu:
   "1. Upload firmware", "shift + 2. Motherboard test", "shift + 3. Function test",
   "7. Factory reset", "8. Format drive", and a device id line. *verified (E2,
   emulator screenshot)*
3. **The application `OP1_vdk.ldr`**, loaded by TE-BOOT from the YAFFS2
   filesystem. Its L1 blocks are XTEA-encrypted; TE-BOOT decrypts them with a
   key read from OTP. SDRAM blocks are plaintext. *documented (op1-sdk
   internals) and verified (our static analysis: flagged L1 blocks)*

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

## Open question: will TE-BOOT run an image we built?

Every existing mod (Opus, op1r, Hundekraft, op1-sdk) keeps TE's encrypted L1
blocks and patches only plaintext SDRAM code. None proves that TE-BOOT accepts a
foreign image. Two unknowns:

1. Does TE-BOOT decrypt only blocks flagged `CALLBACK|INDIRECT`? If so, a
   plaintext image loads as-is. An image that loads only into SDRAM and copies
   its own hot code into L1 at startup avoids the question entirely.
2. The application ends with a 256-byte trailer: an `IGNORE` block holding one
   8-byte value repeated ten times. With TE-BOOT's "Signature Key" and OTP code
   nearby, it is probably a key check; it may be verified. *inferred*

**How we settle it safely:** experiment E6 boots a plaintext image through the
real TE-BOOT in op1emu (see [experiments](../experiments/README.md)).

## Sources

- [ADSP-BF52x datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/ADSP-BF522_BF523_BF524_BF525_BF526_BF527.pdf)
- [TE: te-boot guide](https://teenage.engineering/guides/op-1/original/te-boot)
- [iFixit: OP-1 won't reach TE-Boot](https://www.ifixit.com/Answers/View/436861/OP-1+will+not+boot+to+TE-Boot+screen+after+holding+COM+before+power+up)
- op1rescue (chip-off NAND recovery), op1-sdk `docs/internals.md`
