# M3: Hardware baseline

**Status:** plan, 2026-11-30. M3 covers the core firmware that every module
needs and that no module should have to write.

**Confidence labels** are as in docs/hardware: *verified*, *inferred*,
*unknown*.

**Safety.** Every item follows SAFETY.md. Reading a chip is always allowed.
Writes to the power manager, expanders and amplifier must replay TE's
observed values (S4). Anything that writes NAND or a new register needs the
owner's go-ahead first. A **R** in the safety column means the item only
reads. A **W** means it writes, and it is shaded by S4 or S3.

## Already done (M2)

- Boot through TE-BOOT, clocks, crt0 (E14–E22).
- The panel: Samsung variant, 320x160 window to the pixel (E26–E35). Variant A
  and the 400x200 panel are untested on hardware.
- A USB device on endpoint 0: strings, vendor reads, and the restart request
  (E30, E34).
- Restart into TE-BOOT with COM held (E34).

## The list

Ordered by what unblocks the most. Each item gets an experiment number when
it starts.

| # | Item | Safety | What we know | First step |
|---|---|---|---|---|
| 3.1 | **Keys and encoders** | R (plus the expander set-up TE-BOOT already writes) | MCP23017 expanders at 0x20–0x27 *verified (emulator)*. PG0 is the key interrupt; TE-BOOT's handler reads 0x22 register 0x12 *verified (static analysis, E33)*. | Report raw expander reads over USB while each key and encoder is pressed or turned, to build the key map. Then add a driver: interrupt, debounce, quadrature decoding, and a key event queue. |
| 3.2 | **Sound out** | W (codec under S4's data-sheet exception; amplifier replays E3) | The codec is SSM2603-compatible at 0x1A; its MCLK is unknown (audio-codec.md). The plan is to measure MCLK with the outputs off. | Measure MCLK. Then run the SPORT0 DMA audio interrupt with the sub engine and headphones at −24 dB. Then the speaker amplifier with TE's values. |
| 3.3 | **Volume knob** | R | *unknown*: either a potentiometer in the analogue path or an input the firmware reads. | Watch the expander reads (3.1) and the GPIO report (E33) while turning it. |
| 3.4 | **Battery level** | R | An LTC2941 battery gas gauge, according to op1hacks' hardware notes *inferred*. Its address isn't on our bus map yet. TE's strings include a battery debug line (`chg: %i vbus: %i`). | Find the gauge's address and its reads in TE-BOOT, the stock app and the data sheet. Report charge over USB with USB in and out. |
| 3.5 | **Charging** | R at first | The power manager is an LTC3576 at 0x09 *inferred*. Chargers of this kind usually charge on their own with no firmware help; to check against the data sheet. TE-BOOT writes only register 0x02. | Before writing any code, measure it: with JimOS running and USB in, does the gauge's charge go up? If yes, M3 only needs to show charging. If no, find the stock firmware's writes and replay them under S4. |
| 3.6 | **Power switch and shutdown** | R, then W | With USB in, the switch doesn't turn JimOS off (E33). The cause is unknown. TE-BOOT does turn off, so it must do something JimOS doesn't. | Find what TE-BOOT reads or writes when the switch moves (op1emu trace of its idle loop and interrupts, port H included). Shutdown also needs a low-battery cut-off and a clean stop (audio muted first). |
| 3.7 | **Audio interrupt and main loop** | none | Designed in system-budget.md: audio IRQ, frame timer, main loop, lock-free queues. | Build it in the simulator with the runner, then move it to the device with 3.2. |
| 3.8 | **Display pipeline** | none | The CPU draws into one frame (E35). system-budget.md recommends L1 tiles and dirty rectangles. | A frame timer and dirty tiles. Protect the OLED: dim, or blank after inactivity. |
| 3.9 | **Crash screen** | none | Today a crash shows nothing. | Exception and watchdog handlers that draw the fault and report it over USB, then wait for a restart. |
| 3.10 | **Sound in** | W (codec, S4) | The mic and line in come through the codec ADC. FM radio is a separate chip *unknown*. | After 3.2: ADC on, levels shown on screen. |
| 3.11 | **Accelerometer** | R | 0x53, ADXL345-style *documented (op1emu)*. | Read and report it. It's cheap, and modules may want it. |

## Not in M3

- **Storage.** A user filesystem on NAND, USB disk mode, saving patches and
  recordings. NAND is SAFETY.md's most guarded area. It needs its own plan,
  its own safety review and the owner's approval before any code is written.
  Until then, everything lives in RAM, and patches can come over USB.
- **USB MIDI and USB audio.** These come after the module platform. The
  endpoint-0 device stays the diagnostic channel.
- **Variant A and the 400x200 panel.** They need owners of those units.

## Exit criteria

- On battery, the unit boots into JimOS and plays the sub engine from the
  keyboard through the speaker and the headphones. The encoders change its
  four parameters.
- The screen shows the battery level and whether it is charging.
- The power switch turns the unit off, with or without USB.
- A crash shows a crash screen instead of a frozen picture.
- Every item is logged in docs/experiments, and `scripts/check.sh --device`
  passes.
