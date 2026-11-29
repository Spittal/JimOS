# The display

Confidence labels as in [boot-chain.md](boot-chain.md): **verified** (we
observed it), **documented**, **inferred**. "Observed" here means observed in
op1emu running the stock TE-BOOT v2.30, which the emulator executes
instruction by instruction; how faithfully op1emu models the panel itself is
noted where it matters.

## Interface

- **Pixels:** the PPI, 16-bit output, fed by DMA channel 0. TE-BOOT sets
  `PPI_COUNT` 199 (200 pixels a line), `PPI_FRAME` 400 lines, `PPI_DELAY` 0,
  then `PPI_CONTROL` 0x380F (enabled, output, transfer type 3, port
  configuration 0, 16-bit data), and writes `PPI_CONTROL` again for every
  frame. Every frame is the full 400 lines of 200 pixels: TE-BOOT never sends
  a partial frame. *verified (TE-BOOT menu run, display trace)*
- **Orientation:** the frame is the landscape screen rotated: screen column x
  is line 399 − x, screen row y is the pixel in the line. *verified (E14: a
  test pattern drawn that way shows the right way up)*
- **Controller registers:** a separate 16-bit bus on PORTF (data) and PORTG
  (chip select PG5, register select PG2, read PG4, write PG11), driven by the
  CPU, not by DMA. *documented (op1emu's wiring, cpu.cpp)*
- **Frame sync:** the panel's tearing-effect signal on PG3, 60 Hz in the
  emulator. *documented (op1emu)*
- **Panel variants:** 400×200 (rev 1, what op1emu emulates), 376×188 (rev 2)
  and 320×160 (FE). TE-BOOT reads an ID register first; it probably selects
  geometry from it. *inferred*

## TE-BOOT's controller sequence

Observed at the pin level with `OP1EMU_PIN_TRACE` (patch 0005) and
`OP1EMU_TWI_TRACE`: stock TE-BOOT v2.30 booted to its menu in op1emu, erased
NAND, synthetic OTP, deterministic (M2.1). An earlier reading from op1emu's own
panel log (patch 0002) missed 14 register writes and every pause; that log's
idea of register select and data is not the bus's. *verified (emulator)*

**The bus.** Data on PORTF (PF0-15). On PORTG, all active low: register
select RS = PG2, read RD = PG4, chip select CS = PG5, write WR = PG11. A
write: RS to its level, CS low, WR low, the word on PORTF, WR high (the word is
latched here), CS high. A read, inside the same chip select: PORTF to input,
RD low, RD high, then PORTF is sampled. TE-BOOT sets the pins up three times
(PORTF and the four strobes to GPIO outputs, all high). PG14 is set high, as
an output, by TE-BOOT's INIT, before an application runs; nothing here
changes it. *verified (emulator)*

**The sequence**, 0.5-1.0 s after reset (times from the trace):

1. **Power:** the power manager's register 2 to 0x00 (I²C 0x09), 40 ms, the
   bus pins set up, register 2 to 0x03. Then expander 0x20's port B outputs
   (register 0x15) go 0x00 → 0x08, around the ID reads 0x00 → 0x08 → 0x28.
2. **ID reads:** RS low write 0x00A1, then RS high and 5 reads; the same for
   0x0004.
3. **A pulse:** 100 ms later port B 0x28 → 0x20 → 0x28 (bit 3 low and back:
   a reset, inferred), 11 ms.
4. **A read-back pass:** 218 RS-high writes `0x0F15`, `0x0F00` … `0x0FD8`,
   each followed by one read.
5. **65 register writes,** each an RS-high word `register << 8 | value`
   followed by `0x0F00 | register` and one read (a read-back, inferred), with
   pauses: 8 power settings `0x20`-`0x27`; the power-up of register 0x20 in
   stages, 01 → 11 → 31 → 71 → 72 → 73, after pauses of 10, 20, 60, 60 and 20
   ms; 10 ms; `0x03` = 0x04; 100 ms; configuration `0x01`-`0x0E`, gamma
   `0x30`-`0x41`, window `0x10`-`0x17`, `0x11` = 0x08 then 0x00.
6. **Memory clear:** 96,000 RS-low words of 0 (400 × 240: the controller's
   memory is taller than the 200 lines shown), 9.4 ms.
7. **13 more register writes:** the window again with `0x15` = 0xC7 (199)
   where it was 0xEF (239), `0x11` = 0x08, 0x00, then `0x10` = 0x01,
   `0xD4` = 0x02, `0x03` = 0x0C, 40 ms, `0x04` = 0x02 (display on, inferred).
8. **To the PPI:** PORTG_MUX |= 0x0400, PG5 to its peripheral function,
   PORTF_MUX |= 0x1000, `0xFFC03288` |= 1 (not identified), PG3 (the panel's
   frame sync) an interrupt input. Before each frame: RS low, PORTF to the PPI,
   PG11 to the PPI.

The whole script, with every word, read and pause, is
[`platform/op1/panel_sequence.def`](../../platform/op1/panel_sequence.def),
generated from the traces by `tools/panel_script.py`.

**Caveats.** op1emu answers every read with the last word written, so
TE-BOOT never saw a real ID or read-back here, and it does not model the
panel's registers; on hardware TE-BOOT may branch on what it reads. What the
words mean (whether `0x0Fxx` reads a register or writes register 0x0F) is not
known, which is why JimOS replays the traffic, not an interpretation.

## Panel variants

The firmware supports three panel families, chosen at boot by probes
(Hundekraft's study of R246; op1emu patch 0006 answers them, and TE-BOOT v2.30
then takes each path, E16):

| Variant | Pixels | Probe answer | TE-BOOT's set-up |
|---|---|---|---|
| default | 400x200 | none of the below | the 65-write sequence above, 16-bit bus |
| B (SSD1963) | 376x188 | command `0xA1`, 5 reads: `01 57 61 01 FF` | another sequence after the first probe |
| C2 | 376x188 | read of register `0x15` (word `0x0F15`): `0xEF` | another sequence after the read-back pass begins |
| A | 320x156 | command `0x04`, 5 reads: `xx FE 94` | standard DCS-style commands over an 8-bit bus: sleep out (`0x11`), status reads, gamma (`0x26`), `0x3A` = 0x05 (16-bit colour), a colour table (`0x2D`), `0x36`; a 153,600-byte clear (320x240 x 2); `0x2A`, tearing effect on (`0x35`), display on (`0x29`); then `0x2C` before each frame |

Everything before the probe that tells them apart (the I²C power steps and
the ID reads) is the same in every path. **The test unit (2026-11-29):**
TE-BOOT v2.30's menu, photographed, fits a window of about 330 x 170 panel
pixels (measured with the menu's own 37-character id line as the ruler), and
starts its text about 18 pixels in, where the 400x200 and 376x188 menus
start at 82 and 60: most likely variant A. *inferred (photo)*

## Safety

The register groups look like the panel's own power supply (`0x20`-`0x27`,
stepped up in stages) behind a supply and reset switched over I²C. A wrong
value or order could plausibly harm an OLED panel. SAFETY.md S8: the guarded
driver, `platform/op1/panel.c`, only plays `panel_sequence.def`, never sooner
than TE-BOOT, and its I²C steps go through the S4 allowlist.
`scripts/emu-panel-check.sh` boots an image the real way in op1emu and checks
that its traffic on both buses equals TE-BOOT's, step for step (M2.1: 96,360
steps, identical).

## Open questions

| Question | How to answer |
|---|---|
| Does the controller accept partial windows (system-budget option C)? | identify the controller from the ID read and its datasheet; the window registers `0x10`-`0x17` are set twice by TE-BOOT already |
| What does the real panel answer to the ID and read-back reads, and does TE-BOOT branch on it? | read TE-BOOT's code around the reads; record the answers on hardware (the driver keeps the ID words) |
| Which panel does a given unit have? | the TE-BOOT menu's size on screen; the script is for the 400x200 one |
| What the stock application (not TE-BOOT) sends: other values, other panels? | trace the application in op1emu; needs it to boot there (E6) |
| Why 96,000 words in the clear? | 400 × 240: the controller's memory; the window is then set to 200 lines |
