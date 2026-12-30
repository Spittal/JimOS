# I²C bus

The BF524's TWI controller (`0xFFC01400`) talks to the OP-1's external chips.
Some of them control power, which is why every write goes through an allowlist
([SAFETY.md](../../SAFETY.md), rule S4).

## Devices

| Address | Device | Confidence | Evidence |
|---|---|---|---|
| 0x09 | Power manager, LTC3576 (charger, USB power, 3 I²C-adjustable buck regulators) | inferred | community board identification; LTC3576's fixed I²C address; op1emu models a dummy device here |
| 0x20–0x27 | MCP23017 16-bit I/O expanders (keys, encoders, LEDs, some outputs) | verified (emulator) | op1emu models them; TE-BOOT configures all of them (E3) |
| 0x53 | ADXL345-style accelerometer | documented | op1emu model |
| 0x58 | Speaker class-D amplifier with AGC | inferred | write pattern to registers 1–7 matches TE's `classd_controller` strings (enable, AGC attack/release/hold, gain, limiter, compression) |
| 0x1A | Embedded audio codec (SSM2603-compatible, inside the BF524C) | documented / inferred | the BF52xC data sheet gives 0x1A or 0x1B by the CSB pin; op1emu attaches a device at 0x1A; see [audio-codec.md](audio-codec.md) |
| 0x54 | The volume knob, read as a value (op1emu models a "potentiometer" here, device unidentified) | inferred | op1emu's model; the knob moves no expander pin (E38) |
| 0x11 | FM receiver, a Silicon Labs **Si4704** (GET_REV: firmware 5.0, component 7.0, revision D), on a flex; commands, not registers (AN332) | verified (E210) | TE-BOOT's function test (E208): the address in its transfer routine, AN332's command and property numbers; op1emu attaches a dummy answering 0x80 |
| 0x18 | Unknown | — | op1emu attaches a dummy; TE-BOOT does not write it |

## What TE-BOOT writes (E3)

Recorded by booting TE-BOOT v2.30 to its menu in op1emu with our bus-trace
patch (`scripts/emu-teboot.sh`, in the history until 2026-12-12, ADR 0021).

- **Power manager (0x09):** a single register, 0x02, written 0x00 and then 0x03
  about 40 ms later. Nothing else.
- **Amplifier (0x58):** registers 0x01–0x07 written in order at boot, then
  re-written after about 1.1 s, with register 0x01 finally set to 0x23.
- **Expanders:** direction, pull-up, polarity and interrupt configuration, plus
  output latch writes on 0x20 port B (values 0x00, 0x08, 0x20, 0x28). Those
  outputs may switch power rails, which is why expander writes are allowlisted
  value by value too.
- **Which of these belong to the panel (M2.1).** The pin and I²C traces of
  the same run put the power manager's two writes and every 0x20 port B write
  inside the panel's power-up, interleaved with its bus traffic: power manager
  0x00, 40 ms, 0x03, then port B 0x00 → 0x08 → 0x00 → 0x08 → 0x28 around the
  ID reads and a 0x28 → 0x20 → 0x28 pulse 100 ms later. So register 2 likely
  enables the panel's supply, and port B bits 3 and 5 its supply and reset
  (inferred; [display.md](display.md)). On the real boot path TE-BOOT's INIT
  writes only expander 0x20's configuration (port B outputs 0x00), the
  amplifier, expander 0x25 and a one-byte probe of 0x1A before an application
  runs; the rest is the application's to do.

All 69 distinct (device, register, value) writes are in
[`platform/op1/twi_allowlist.def`](../../platform/op1/twi_allowlist.def).

## Caveats

- op1emu answers reads from unmodelled chips (0x09, 0x18, 0x58) with 0x00. On
  hardware, TE-BOOT may branch differently (for example on battery or USB state)
  and write other values. The allowlist is a floor, not a full map; hardware
  observation (for example with a logic analyser on the bus) would complete it.
- What the register values mean is not yet decoded. We replay them; we do not
  invent new ones. The one exception is the audio codec, configured from its
  data sheet (SAFETY.md S4; [audio-codec.md](audio-codec.md)).
