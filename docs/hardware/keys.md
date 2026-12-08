# Keys and encoders

Measured on a unit (E38, 2026-11-30): the owner pressed every key and turned
every encoder while `PINMAP.OP1` logged the expanders' pins over USB. Every
pin matched op1emu's model (`gui/ui.json`, MIT), and JimOS uses op1emu's names
for the keys (`jim/input.h`). *verified (device)*

## The expanders

Five MCP23017 expanders on I²C (0x22-0x26), set up by TE-BOOT's own traffic,
which every panel script replays (S8). Keys are active low (0 while pressed),
with no bounce visible at a 10 ms scan.

| Expander | Holds | Interrupt |
|---|---|---|
| 0x22 | the four encoders (quadrature and presses); A0-A3 are the key expanders' interrupt lines | PG0 (E33) |
| 0x23 | help, tempo, the mode keys, t1-t4, lift, drop, split, three black keys | 0x22 A0 |
| 0x24 | s4-s8, seq, eleven keyboard keys | 0x22 A1 |
| 0x25 | transport, left, right, shift, mic, usb (COM), s1-s3, five keyboard keys | 0x22 A3 |
| 0x26 | six keyboard keys (A0-A5); A6, A7 and port B are not keys | 0x22 A2 |

An interrupt line goes low when its expander's inputs change and stays low
until its GPIO is read. So one read of 0x22 says which key expanders have
news.

## Pins

Bits are A0-A7, then B0-B7.

| Pin | 0x23 | 0x24 | 0x25 | 0x26 |
|---|---|---|---|---|
| A0 | help | s4 | c4# | g4 |
| A1 | tempo | s5 | rec | a4 |
| A2 | synth | s6 | play | b4 |
| A3 | drum | s7 | stop | c5 |
| A4 | tape | s8 | left | d5 |
| A5 | mixer | seq | right | e5 |
| A6 | t1 | d4# | shift | - |
| A7 | t2 | f4# | f3 | - |
| B0 | t3 | g4# | g3 | - |
| B1 | t4 | a4# | a3 | - |
| B2 | lift | c5# | b3 | - |
| B3 | drop | d5# | mic | - |
| B4 | split | c4 | usb (COM) | - |
| B5 | f3# | d4 | s1 | - |
| B6 | g3# | e4 | s2 | - |
| B7 | a3# | f4 | s3 | - |

The keyboard runs from F3 to E5: 24 keys, 14 white and 10 black.

## Encoders (0x22)

| Encoder | Colour | Quadrature (first, second) | Press |
|---|---|---|---|
| enc1 | blue | B0, B1 | B4 |
| enc2 | green | B2, B3 | B5 |
| enc3 | white | A4, A5 | B6 |
| enc4 | orange | A6, A7 | B7 |

Each encoder rests at both 00 and 11, so one detent is half a quadrature
cycle. Clockwise, the first pin changes first: 00 → 10 → 11 → 01 → 00.

## The jacks (E198)

Expander **0x27** (the MCP23008 that lights the LEDs, E84) holds the audio jacks' switches on its two pulled-up
inputs: **GP6 the input jack, GP7 the output jack, each 1 with a cable in**, 0 without. Measured twice on the unit
(output, then input). The stock firmware sets them up (IODIR bits 7-6 inputs, GPPU 0xC0) and reads 0x27's GPIO
register; JimOS reads it in the keys' background scan (every 100 ms) and logs each change ("jacks: ...").

## Not on the expanders

- **The volume knob** changes no expander pin. op1emu models it as an I²C
  device at 0x54 that the firmware reads (its source: "figure out the exact
  device"). *inferred*. Reading it needs a further S4 approval with
  provenance.
- **Expander 0x20** (the panel's power): **A6 and B6 are the power switch**
  (E73): 1 on, 0 off. A6 interrupts on change through PG0. They looked like
  pins that "toggle together in bursts" before that was known. A7 and B7 pulse with key interrupts,
  which suggests 0x22's interrupt is also wired there. Their purpose is
  unknown.
