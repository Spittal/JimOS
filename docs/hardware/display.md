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

Observed with `OP1EMU_DISPLAY_TRACE` (patch 0002), stock TE-BOOT v2.30,
erased NAND, synthetic OTP, deterministic run. Each register write is two bus
words, `reg << 8 | value` and then `0x0F00 | reg`.

1. Select `0x000`, then `0x0A1` and read it five times (an ID read), select
   `0x004` and read five times.
2. A read-back pass: for each of `0xF00`–`0xFD8`, write the word and read one.
3. 51 register writes, in this order:

   ```
   20=01 21=33 22=06 23=0F 24=6A 25=05 26=06 27=42      power settings
   20=11 20=31 20=71 20=72 20=73                        power-up in stages
   03=04 01=00 02=42 06=0C 07=0C 08=0C 09=74 0A=11
   0B=00 0C=00 0D=00 0E=00                              configuration
   30=05 31=05 32=05 33=39 34=40 35=4B 36=17 37=18
   38=15 39=12 3A=14 3B=11 3C=0F 3D=1A 3E=14 3F=00
   40=3B 41=3C                                          gamma
   10=00 12=00 13=00 14=00 15=EF 16=0F 17=18 11=08      RAM / window
   ```

4. `0x1100`, select `0xF11`, then 96,025 data words of 0 (a memory clear),
   then the PPI set-up above.

The register groups (power `0x20`–`0x27`, configuration `0x01`–`0x0E`, RAM
`0x10`–`0x17`, gamma `0x30`–`0x41`) are op1emu's names; we have not
identified the controller. op1emu treats most of these words as data with no
register selected, so its model of the register-select line is incomplete;
the words themselves are what TE-BOOT puts on the bus.

## Safety

Registers `0x20`–`0x27` look like the panel's own power supply, stepped up in
stages (`0x20`: 01 → 11 → 31 → 71 → 72 → 73). A wrong value there could
plausibly harm an OLED panel. Until a rule covers it, JimOS code sends no
controller register writes at all: `platform/op1/op1_display.h` only streams
pixels, which is enough for the emulator. SAFETY.md rule S8 covers it: only
the guarded driver may touch the controller's bus, and it may only replay
[`platform/op1/panel_sequence.def`](../../platform/op1/panel_sequence.def),
this sequence, in order, each step with its provenance.

## Open questions

| Question | How to answer |
|---|---|
| Does the controller accept partial windows (system-budget option C)? | identify the controller from the ID read and its datasheet; or the RAM/window registers `0x10`–`0x17` set from a JimOS image on hardware, once allowed |
| What the stock application (not TE-BOOT) sends: other values, other panels? | trace the application in op1emu; needs it to boot there (E6) |
| Why 96,025 words in the clear? | likely the controller's RAM size; unexplained |
