# The display

Confidence labels as in [boot-chain.md](boot-chain.md): **verified** (we
observed it), **documented**, **inferred**. "Observed" here means observed in
op1emu running the stock TE-BOOT v2.30, which the emulator executes
instruction by instruction; how faithfully op1emu models the panel itself is
noted where it matters.

## Interface

- **Pixels:** the PPI, fed by DMA channel 0. For the default panel TE-BOOT
  sets `PPI_COUNT` 199 (200 pixels a line), `PPI_FRAME` 400 lines,
  `PPI_DELAY` 0, then `PPI_CONTROL` 0x380F (enabled, output, transfer type 3,
  port configuration 0, 16-bit data), and writes `PPI_CONTROL` again for
  every frame. Every frame is the full 400 lines of 200 pixels: TE-BOOT never
  sends a partial frame. For variant A: `PPI_CONTROL` 0x008F (8-bit data,
  packing: each 16-bit DMA word leaves as two bytes), `PPI_COUNT` 311 (312
  bytes, 156 pixels), `PPI_FRAME` 320, and the command `0x2C` on the bus
  before each frame, about 30 a second. *verified (TE-BOOT menu runs, display
  and pin traces, E17)*
- **Clocks and syncs:** the PPI sends with frame syncs from timers 0 (each
  line: period = samples a line, counting the PPI clock) and 1 (the frame:
  width = samples × lines), and its clock comes from timer 7 (from the system
  clock: period 14 for the default panel, 7 for variant A, width 3). TE-BOOT
  sets them up once, and each frame stops timers 0 and 1, sets the DMA,
  enables the PPI and starts timers 0, 1 and 7. Without them the PPI sends
  nothing on hardware; op1emu does not model them. *verified (register write
  traces, E19); their wiring to the panel inferred*
- **Reads** are sampled while RD is low: the panel releases the data lines as
  RD rises. *verified (TE-BOOT's trace; the first hardware run, E19)*
- **PH9** is driven low by TE-BOOT just before the panel's first I²C write,
  on every path. What it switches is not known (a panel supply or reset,
  inferred from where it sits). *verified (pin trace, E19)*
- **Orientation:** the frame is the landscape screen rotated: screen column x
  is line width − 1 − x, screen row y is the pixel in the line. *verified (E14
  for the default panel; E17 for variant A, TE-BOOT's own menu)*
- **Byte order on variant A's 8-bit bus:** which byte of a pixel leaves first,
  and which the panel expects, is not known; TE-BOOT's menu is white on black,
  which looks the same either way. The first hardware frame (colour bars)
  will show it. *open*
- **Controller registers:** a separate 16-bit bus on PORTF (data) and PORTG
  (chip select PG5, register select PG2, read PG4, write PG11), driven by the
  CPU, not by DMA. *documented (op1emu's wiring, cpu.cpp)*
- **Frame sync:** the panel's tearing-effect signal on PG3, 60 Hz in the
  emulator. *documented (op1emu)*
- **Panel variants:** four, told apart by probes: see [Panel variants](#panel-variants).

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

The firmware supports four panels, chosen at boot by probes (Hundekraft's
study of R246; op1emu patch 0006 answers them, and TE-BOOT v2.30 then takes
each path, E16). TE-BOOT's tests, found by varying the emulated answers (patch
0008, E17), look at the low byte of each read only:

| Variant | Pixels | Probe answer | TE-BOOT's set-up |
|---|---|---|---|
| default | 400x200 | none of the below | the 65-write sequence above, 16-bit bus |
| B (SSD1963) | 376x188 | command `0xA1`, 5 reads: `01 57 61 01 FF`; tested: reads 2 and 3 are `57 61` | another sequence after the first probe |
| C2 | 376x188 | read of register `0x15` (word `0x0F15`): `0xEF`; tested: exactly that | another sequence after the read-back pass |
| A | 320x156 | command `0x04`, 5 reads: `xx FE 94`; tested: reads 2 and 3 are `FE 94` | standard DCS-style commands over an 8-bit bus: sleep out (`0x11`), status reads, gamma (`0x26`), `0x3A` = 0x05 (16-bit colour), a colour table (`0x2D`), `0x36`; a 153,600-byte clear (320x240 x 2); `0x2A`, tearing effect on (`0x35`), display on (`0x29`); then `0x2C` before each frame |

Everything before the probe that tells them apart (the I²C power steps and
the ID reads) is the same in every path; variant A's path stays the same for
seven steps more (the panel's reset pulse), and parts at step 21.
`panel_sequence.def` holds the DEFAULT script and variant A's (P2); the
driver switches at the probe, as TE-BOOT does.

**Which panel is this unit's?** TE-BOOT's menu, rendered by TE-BOOT itself in
op1emu for each variant (E17), measured:

| Variant | Screen | Menu text starts at x | Id line (37 characters) |
|---|---|---|---|
| default | 400x200 | 83 | 200 px, 50% of the width |
| A | 320x156 | 3 | 198 px, 62% |
| B | 376x188 | 120 (and mirrored) | 197 px, 52% |
| C2 | 376x188 | 59 | 195 px, 52% |

The test unit's menu (photographed 2026-11-29) has the id line about 60% of
the visible width, with the text near the left edge: variant A. *verified
(the owner compared the unit's menu by eye with the four emulated menus,
2026-11-29, as SAFETY.md S8 requires)*

## Safety

The register groups look like the panel's own power supply (`0x20`-`0x27`,
stepped up in stages) behind a supply and reset switched over I²C. A wrong
value or order could plausibly harm an OLED panel. SAFETY.md S8: the guarded
driver, `platform/op1/panel.c`, only plays `panel_sequence.def`'s scripts,
never sooner than TE-BOOT, and its I²C steps go through the S4 allowlist. No
frame is sent unless a whole script has played. Until 2026-12-12 (ADR 0021),
`scripts/emu-panel-check.sh` booted an image the real way in op1emu and checked that its traffic on both
buses equalled TE-BOOT's, step for step: default 96,360 steps, variant A 28
steps and its per-frame command, identical; B and C2 stop on TE-BOOT's common
prefix and send no frame.

## Open questions

| Question | How to answer |
|---|---|
| Does the controller accept partial windows (system-budget option C)? | identify the controller from the ID read and its datasheet; the window registers `0x10`-`0x17` are set twice by TE-BOOT already |
| What does the real panel answer to the status and read-back reads, and does TE-BOOT branch on them? | vary the emulated answers as for the probes (patch 0008); record them on hardware (the driver keeps the ID words) |
| Which panel does a given unit have? | its TE-BOOT menu against the table above |
| Variant A: which byte of a pixel first? | colour bars on the first hardware frame |
| What the stock application (not TE-BOOT) sends: other values, other panels? | trace the application in op1emu; needs it to boot there (E6) |
| Why 96,000 words in the clear? | 400 × 240: the controller's memory; the window is then set to 200 lines |

## The visible area (Samsung panel, test unit)

Of the 320 x 160 window (E35), the bezel hides columns 317–319 and rows
147–159. Measured with the safe-area finder (shift + help) on the test unit
(E42). JimOS's safe area is 0,0,317,147. Other units may differ by a pixel:
the finder is in every `jimos-os` image.
