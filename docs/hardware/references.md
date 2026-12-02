# Reference manuals: read before experimenting

**The rule (the owner, 2026-12-02).**
- **Before code or a device test that touches a chip or a core feature**
  (registers, reset, interrupts, caches, DMA, a peripheral), read what its
  manual says.
- **Cite it:** the chapter and page, in the code's comment and in the
  experiment entry.
- **Then test,** to confirm the manual's prediction on this unit.

**Why.** E95 cost three hangs and three unplugs, on behaviour that the
BF52x hardware reference states on page 12-8: WDRO is cleared only once the
watchdog is disabled, and an enabled watchdog with WDRO set counts from
0xFFFFFFFF.

**What each source is good for.** The manual says what the chip should do.
It doesn't describe the OP-1's board, and it can be wrong. Silicon anomalies
are the known cases.
- **What TE does on this board** (traces, stock behaviour; SAFETY.md S4, S8)
  remains the evidence for writes.
- **The unit** remains the final word.

## Where they are

The PDFs live in `local/datasheets/` (git-ignored: these are the vendors'
documents, not ours to redistribute). Short quotes with a page reference are
fine in our docs.

Searchable text copies are in `local/datasheets/text/`, made with
`pdftotext -layout`:

```sh
grep -n -i "WDRO" local/datasheets/text/ADSP-BF52x_hwr_rev1.2.txt
```

Page references are printed in the text as footers ("12-8 ADSP-BF52x
Blackfin Processor Hardware Reference"). Regenerate the text after adding a
PDF:

```sh
for f in local/datasheets/*/*.pdf; do pdftotext -layout "$f" "local/datasheets/text/$(basename "${f%.pdf}").txt"; done
```

## What we have

| Document | Covers | Used for |
|---|---|---|
| ADSP-BF52x Hardware Reference, rev 1.2 (Feb 2013), `adi/ADSP-BF52x_hwr_rev1.2.pdf` | the chip's system side: chapters below | E95 (watchdog, resets, NMI) |
| Blackfin Processor Programming Reference, rev 2.2 (Feb 2013), `adi/Blackfin_pgr_rev2.2.pdf` | the core: instruction set, events and interrupts (NMI, RETN, exceptions), L1 caches, CPLBs, `IMEM_CONTROL` | E95 and later; the crash handler (E69) |
| ADSP-BF522/524/526 silicon anomaly list, rev H (Jan 2016), `adi/adsp-bf522-bf524-bf526-anomaly.pdf` | known silicon bugs and workarounds | 05000475: never change the PLL from SDRAM code (`clocks.c` stays in L1, E95) |
| ADSP-BF52x data sheet, rev D (Jul 2013), `adi/ADSP-BF522_…BF527.pdf` | the non-C parts' data sheet: pins, limits, timing | |
| ADSP-BF52xC data sheet, rev A, `adi/ADSP-BF522C_…pdf` | pins, electrical limits, timing, the memory map | SAFETY.md S4/S8 limits |
| SSM2603 data sheet, rev D | the codec | E46–E65 (audio-codec.md) |
| LTC3576 data sheet | the power manager (charger, USB OTG, regulators) | battery and power (E66, E74–E83) |
| LTC2941 data sheet, rev C | the battery gauge | E66 |

The BF52x hardware reference's chapters:

| Ch. | Title | Ch. | Title |
|---|---|---|---|
| 1 | Introduction | 14 | Real-Time Clock |
| 2 | Chip Bus Hierarchy | 15 | Parallel Peripheral Interface (the panel's video) |
| 3 | Memory (L1, SDRAM map) | 16 | Security |
| 4 | One-Time Programmable Memory (**never written**, SAFETY.md S1) | 17 | System Reset and Booting (reset types p. 17-5, software resets 17-6) |
| 5 | System Interrupts | 18 | Dynamic Power Management |
| 6 | Direct Memory Access | 19 | System Design |
| 7 | External Bus Interface Unit (SDRAM) | 20 | NAND Flash Controller (**S3**) |
| 8 | Host DMA Port | 21 | Ethernet MAC |
| 9 | General-Purpose Ports (**S8**) | 22 | SPI-Compatible Port Controller |
| 10 | General-Purpose Timers | 23 | Two-Wire Interface Controller (I2C, **S4**) |
| 11 | Core Timer | 24 | SPORT Controller (audio) |
| 12 | Watchdog Timer (WDOG_CTL p. 12-8) | 25 | UART Port Controllers |
| 13 | General-Purpose Counter | 26 | USB OTG Controller |

## Missing

- **The panel's controller data sheets** (display.md).

**Read the anomaly list** before relying on a peripheral or a core feature.
It's 25 pages, and one entry (05000475) already caught a lockup E95 would have
shipped.
