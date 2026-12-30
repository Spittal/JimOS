# The audio codec

Confidence labels as in [boot-chain.md](boot-chain.md).

## What it is

The OP-1's processor is an ADSP-BF524**C**: the "C" parts embed a low-power
stereo audio codec, register-compatible with ADI's SSM2603 (24-bit ADC and
DAC, line and mic inputs, headphone and line outputs). *documented (ADI part
naming; the stock application's part-number string and codec vocabulary,
docs/research)*. TE's `codec.cpp` controls it over TWI ("twi audio read
callback failed"). *verified (strings in the stock application)*

Sources, kept locally in `local/datasheets/adi/` (not redistributed):

- **ADSP-BF522C/BF523C/BF524C/BF525C/BF526C/BF527C** data sheet, Rev. A,
  March 2010: the codec's pins, control interface, sampling-rate tables
  (pp. 9-10) and full register map (pp. 15-20).
  [analog.com](https://www.analog.com/media/en/technical-documentation/data-sheets/ADSP-BF522C_BF523C_BF524C_BF525C_BF526C_BF527C.pdf)
- **SSM2603** data sheet, Rev. D: the same register set, plus the control
  register sequencing the BF52xC sheet leaves out (p. 17).
  [analog.com](https://www.analog.com/media/en/technical-documentation/data-sheets/SSM2603.pdf)

## Control

- **Bus and address.** With CMODE low the control port is 2-wire (TWI); the
  address is `0011010` (0x1A) with CSB low, `0011011` (0x1B) with CSB high. CSB
  has an internal pull-up, so the board decides. op1emu attaches a device at
  0x1A, and TE-BOOT's INIT addresses 0x1A first thing (a one-byte write of
  0x00, M2.1's I²C trace): a probe of the codec, it seems. *documented (data
  sheet p. 11); the OP-1's choice inferred, with TE-BOOT's evidence*
- **Write format.** 16 bits, MSB first: 7-bit register address, then 9-bit
  data. On TWI that is two bytes after the device address: `R << 1 | D8`,
  then `D7..D0`. Registers can also be read back (data sheet, Figure 13).
- **Registers.** R0/R1 line input volume and mute, R2/R3 headphone volume
  (0x79 = 0 dB, 1 dB steps, +6 dB maximum, ≤ 0x2F mute), R4 analog path
  (DAC select, bypass, sidetone, mic), R5 digital path (DAC mute,
  de-emphasis, ADC high-pass), R6 power management, R7 digital interface
  (master/slave, word length, format), R8 sampling rate, R9 active, R15
  reset.

## Sequencing (SSM2603 Rev. D, p. 17)

1. Power up what is needed in R6, except the outputs (OUTPD stays 1).
2. Program the other registers, except R9 ACTIVE and the outputs.
3. Wait for the VMID capacitor to charge: t = C × 25,000 / 3.5 (34 ms for
   4.7 µF; the OP-1's capacitor value is unknown, so wait generously).
4. Set ACTIVE, then power up the outputs last. Muting holds the outputs at
   VMID, which keeps them from popping.

## Clocks: the open question

The sampling rate is a fixed divider of the codec's master clock (MCLK), and
the R8 value depends on which clock the OP-1 feeds it:

| MCLK | R8 for 44.1 kHz | Mode |
|---|---|---|
| 11.2896 MHz | 0x020 (SR 1000, BOSR 0) | normal, 256 fs |
| 16.9344 MHz | 0x022 (SR 1000, BOSR 1) | normal, 384 fs |
| 12.000 MHz | 0x023 (SR 1000, BOSR 1, USB) | USB, 272 fs: 44.118 kHz |

Which one the OP-1 uses is not known. A wrong choice gives a wrong sample
rate, nothing worse. The first hardware bring-up configures the codec as
master with the outputs powered down and the DAC muted, counts its frames on
SPORT0 against the CPU's cycle counter (400 MHz), and so measures MCLK
before any sound. op1emu models SPORT0 with the codec as master at 44.1 kHz.

## Safety

The codec's writes follow SAFETY.md S4's codec exception: data-sheet
provenance, the codec's addresses and registers only, headphone volume never
above 0 dB (the allowlist starts at −24 dB), oscillator and clock output never
powered down. Entries: [`platform/op1/twi_allowlist.def`](../../platform/op1/twi_allowlist.def).
