# M3: Hardware baseline, and the developer loop

**Status:** plan, 2026-11-30. M3 covers the core firmware every module needs
and no module should have to write. It also covers the tools that make
working on the device fast. Developer experience is a goal of its own here
(roadmap.md), not polish for later.

**Confidence labels** are as in docs/hardware: *verified*, *inferred*,
*unknown*.

**Safety.** Every item follows SAFETY.md. S4 limits the guarded I²C driver to
one read (the codec's board check) and to allowlisted writes. So new reads
(keys, battery gauge, accelerometer) need an S4 amendment, with provenance
from TE's traces. Reads are low risk, but they are still a rule change, in a
dedicated commit. Writes replay TE's observed values (S4). Anything that
writes NAND or adds a register needs the owner first.

In the Safety column:

- **R** means it only reads, and needs the S4 read amendment.
- **W** means it writes under S4.
- **S5** means the item needs the S5 change proposed below.
- **none** means it touches no external chip.

## Already done (M2)

- Boot through TE-BOOT, clocks, crt0 (E14–E22).
- The panel: Samsung variant, 320x160 window to the pixel (E26–E35).
- A USB device on endpoint 0: strings, vendor reads, and the restart request
  (E30, E34).
- Restart into TE-BOOT with COM held (E34).

## How the loop works today, and the target

Today, changing one line of device code means:

1. Hold COM and switch on.
2. Upload mode, copy the package, eject.
3. TE-BOOT installs it.
4. Power cycle.
5. Read the result from the screen or a photo.

That takes about a minute of the owner's hands per try. Logs are strings in
USB descriptors.

The target is `jimos run`. It builds, sends the image over USB into RAM, starts
it, and streams its log to the terminal, in seconds and with no hands on the
unit. A module change goes further: `jimos push` swaps the module while the
OS keeps playing. Installing with TE-BOOT becomes something done only for
releases.

## The list

Developer-experience items are marked **DX**; the simulator, the AI-first tooling and the op1emu work behind them have their own plan, [developer-experience.md](developer-experience.md). The simulator (3.14) starts first, alongside 3.1, despite its number: hardware items are built against it and then brought to the device. They are ordered with the
hardware items, so that each one lands as soon as it pays off.

| # | Item | Safety | What we know | First step |
|---|---|---|---|---|
| 3.1 | **DX: log stream.** *Built (E37): ring, vendor request 3, `./jimos log`; verified in op1emu, not yet on the unit.* `jim_log(level, ...)` into a ring buffer in SDRAM that survives a warm restart, read over USB by `jimos log` (vendor reads on endpoint 0 at first, a bulk endpoint later). | none | The USB device and vendor reads work (E30, E33). | Add the log module, put the hello and diagnostic output through it, and write the `jimos` CLI (it grows out of `tools/op1_usb.py`). |
| 3.2 | **DX: crash report.** *Done on the unit by RAM runs (E69): exceptions, hardware errors, hangs (the watchdog) and the audio stopping are recorded, the unit restarts through TE-BOOT, the next boot shows a crash page, `jimos crash` decodes it. To confirm on a cold boot: SWRST cleared by a power-on.* Exception, watchdog and "audio stalled for 2 s" handlers that draw the fault on screen and keep a record (SEQSTAT, RETX, registers, stack, log tail). The record survives the restart, and `jimos crash` reads it with symbols resolved from the ELF. | none | A crash today freezes the picture and nothing else. | Exception vector, record, crash screen, then a deliberate fault image to test it. |
| 3.3 | **DX: run over USB.** *Done (E45): `./jimos run` on the unit, with the watchdog's recovery tested.* The resident JimOS takes an image over USB into SDRAM, checks it, and jumps to it. Nothing is written to NAND, and power-cycling brings back the installed JimOS. | S5 | TE-BOOT's LDR format and our loader are known (E6, E14). The image format is ours. | Needs the S5 change below. Then: receive, check CRC and the image header, quiesce USB and DMA, jump. Also op1emu support, so that `jimos run --emu` works the same. |
| 3.4 | **Keys and encoders** *Done on the unit (E38, E39): mapped (docs/hardware/keys.md), the driver feeds the shell. Next: interrupts instead of polling (M3.7).* | R | MCP23017 expanders at 0x20–0x27 *verified (emulator)*. PG0 is the key interrupt, and TE-BOOT's handler reads 0x22 register 0x12 *verified (static analysis, E33)*. | Raw expander reads in the log while the owner presses every key and turns every encoder, to build the key map. Then the driver: interrupt, debounce, quadrature decoding, and a key event queue. |
| 3.5 | **DX: input injection and screenshots.** *Done: input (E61), `./jimos do "down c4; turn enc1 5"`; screenshots (E64), `./jimos screenshot out.png --target device`, 0.3 s on the unit.* `jimos press shift+T1`, `jimos turn enc1 +5`, `jimos screenshot out.png`, so on-device tests can be scripted and docs illustrated. | S5 (injection writes events into the running OS) | The frame buffer is in SDRAM (E35). | It rides on the same vendor channel as 3.3. |
| 3.6 | **Sound out** *Done on the unit (E58, E59): the codec clocks with its input side powered (R6), the audio DMA on channel 4; speaker and amplifier as the stock firmware sets them. The owner played it.* | W (codec under S4's data-sheet exception; amplifier replays E3) | The codec is SSM2603-compatible at 0x1A, and its MCLK is unknown (audio-codec.md). | Measure MCLK with the outputs off. Then the SPORT0 DMA audio interrupt with the sub engine, headphones at −24 dB. Then the speaker amplifier with TE's values. |
| 3.7 | **Audio interrupt and main loop** *Audio done (E60, E61): rendered from the DMA's interrupt (IVG11), main at IVG15; 128-frame halves (about 6 ms), 0 late under load. The encoder read split-phase, finished by the TWI's interrupt (IVG13, E181): drawing no longer waits on the bus. **Open:** the key expanders' reads (2.0-2.2 ms worst a pass) and the sensors' (gauge, accelerometer, volume: 2.6-2.8 ms) still block the main loop; split them as the encoder's (`jim_op1_twi_read_start`), the gauge's repeated start needing its own split. Not urgent while they fall between frames (E181).* | none | Designed in system-budget.md: audio IRQ, frame timer, main loop, lock-free queues. | Build in the simulator with the runner, then on the device with 3.6. |
| 3.8 | **DX: live meters.** *Started (E61): the audio interrupt's load, mean and worst, in the log every 10 s.* A CPU meter per module, audio deadline misses, and memory use, overlaid on screen (a debug key combination) and in `jimos top`. | none | The cycle counter works (E11). | Count cycles around each module's callback in the audio interrupt. |
| 3.9 | **Volume knob** *Done (E65).* | R | An 8-bit I²C ADC at 0x54 (E52), read every 20 ms; it scales the samples, as the stock firmware's does. | |
| 3.10 | **Battery level** *Done as an estimate (E66, E67): in the header on the unit.* | R | The LTC2941 at 0x64 (E52), read every 8 s: status, control (0xE0, the stock firmware's, kept by the gauge) and the charge count. | The percentage rests on unverified constants: 3.10b. |
| 3.10b | **Battery level, properly** *To do (the owner's ask, 2026-12-01).* | R, maybe W | E67's estimate assumes the prescaler code, R_sense = 50 mOhm, full = 0xFFFF and 1,800 mAh, none checked. | 1. ~~Check the register layout and the charge LSB against the LTC2941 data sheet~~ (done, E83: the layout, M and the LSB formula match; R_sense = 50 mOhm is still assumed; the count saturates at 0xFFFF/0x0000). 2. Log a full charge and a full drain under JimOS (`jimos log`) and fit the scale and the full and empty counts to them. 3. Decide with the owner whether JimOS sets the counter at a known point (a gauge write: evidence and approval, S4). 4. Charging state (the stock firmware's `chg`/`vbus`). 5. ~~Redraw the header when the estimate changes~~ (done, E70: within a second). |
| 3.11 | **Charging** *Shown (E70): "+" after the percent while the gauge's count rises. The LTC3576 charges by itself (data sheet: charger on at reset; TE-BOOT's panel sequence, replayed by JimOS, sets the 500 mA USB limit). To measure: the count rising under JimOS from a part-charged battery (the owner: run on battery for a while, then plug in USB).* | R at first | The power manager is an LTC3576 at 0x09 *inferred*. Chargers of this kind usually charge on their own with no firmware help; to check against the data sheet. TE-BOOT writes only register 0x02. | Measure before writing code: with JimOS running and USB in, does the gauge's charge go up? If yes, M3 only needs to show it. If no, replay the stock firmware's writes under S4. |
| 3.12 | **Power switch and shutdown** *Done for USB power (E73–E76): the switch is 0x20's A6; off, JimOS stands by as the stock application does (notes released, video stopped, the panel's supply off); on, it restarts. On battery the switch cuts power in hardware. Left: a low-battery cut-off.* | R, then W | With USB in, the switch doesn't turn JimOS off (E33). The cause is unknown, but TE-BOOT does turn off, so it does something JimOS doesn't. | Trace what TE-BOOT reads or writes when the switch moves (op1emu, idle loop and interrupts, port H too). Also a low-battery cut-off and a clean stop (audio muted first). |
| 3.13 | **Display pipeline** *L1 tiles and memory DMA done (E41); a screensaver after 30 s without input (E47, E68: the JimOS logo bouncing); redrawing only the tiles that changed, for the screensaver (E68); a frame clock, at most 30 presents a second (E78); next: dirty tiles only, a frame clock, and dimming as a setting.* | none | The CPU draws into one frame (E35). system-budget.md recommends L1 tiles and dirty rectangles. | A frame timer and dirty tiles. Protect the OLED by dimming or blanking after inactivity. |
| 3.14 | **DX: the simulator.** The whole OS on the Mac against a simulated hardware layer, headless and deterministic, with an optional window; the same `jimos` verbs as the device. Built early: every item above is written sim-first. | none | Everything below `platform/` is already portable and bit-exact (E4). | The HAL headers and a headless `platform/sim` that reaches the first screen: see [developer-experience.md](developer-experience.md). |
| 3.15 | **Sound in** *The foundation done (E80): the mic to the ADC (R4 0x014, the stock firmware's), SPORT0 receive on DMA channel 3, and each block's input handed to the core (jim_os_audio_in) for M4's modules; the level in the device log. The meter, gain and monitoring are the Input module's (M4).* | W (codec, S4) | The mic and line in come through the codec ADC. FM radio is a separate chip *unknown*. | After 3.6: ADC on, levels on screen. |
| 3.17 | **The bezel, to the pixel.** *Done (E42): the safe-area finder (shift + help) measured 0,0,317,147 on the test unit.* | none | E35: column 319 and row 159 hidden. | A ruler screen in the shell (a debug key combination): numbered edges at every pixel along the right and bottom; the owner reads the last one visible. |
| 3.16 | **Accelerometer** *Read (E79): set up as the stock firmware does, read every 100 ms, logged in milli-g. Not used by the OS yet.* | R | 0x53, ADXL345-style *documented (op1emu)*. | Read and report it. |
| 3.18 | **LEDs: the VU and battery strip** *Added 2026-12-01 (the original OP-1 guide). Mapped (E84): expander 0x27's IODIR bits 0-4, an LED lit when its pin is an output (OLAT 0): 0xDF none ... 0xC0 all five, every value seen on the bus (E52). A VU meter of what is heard (E85, the owner's go-ahead). Later (the owner, 2026-12-01): a charging animation in standby (screensaver-like), and the battery's capacity in the help screen.* | W (expander outputs, S4) | Not mapped. The stock firmware's standby walks expander 0x27's IODIR bits 0-4 while charging (E75): likely these LEDs. | Static reading and the E52 capture first: which expander pins, driven how. Writes only with that evidence (S4). |
| 3.19 | **Line in** *Added 2026-12-01. Selectable (E81): jim_hal_sound_in_select(JIM_SOUND_IN_LINE), the stock firmware's values, acknowledged on the unit; to test with a cable.* | W (codec, S4) | The codec's line input: R4 0x010 (the stock firmware's, E52) selects it instead of the mic; R0/R1 its level (0x100, 0x117 seen, E52). | After 3.15: a selection, tested with a cable in the jack. FM radio and USB audio as sources come later (another chip, unidentified; USB audio after M4). |
| 3.20 | **Real-time clock** *Added 2026-12-01 (the guide: a date and time setting). Read (E82, E84): running; the stock firmware counts days from 2010-01-01, so the unit says 2029-06-13 (never set; today is day 6179). Setting it (an RTC_STAT write, the processor's own) waits for a UI and the owner's say.* | none (the processor's own RTC) | The BF524 has an RTC; JimOS doesn't use it. | Read it: is it running, kept by the battery? Then a time in the log and a setting. |
| 3.21 | **Low-battery shutdown** *Done in code (E83), untested on the unit (it needs a battery near empty): the gauge's VBAT alert (below 3.0 V) twice in a row, not charging: a page for 10 s, then standby with the panel off; charging or the switch restarts it.* | R, then likely W | The LTC2941's data sheet is in local/datasheets/adi (2026-12-01). | Part of 3.10b: what the gauge says near empty (its alert bits), then standby or off before the battery's own protection cuts in. |

## The S5 change that 3.3 and 3.5 need

Approved by the owner on 2026-11-30 and adopted in SAFETY.md S5 ("Developer
commands"). The proposal as written:

> Besides the restart request, `tools/jimos` may send a running JimOS image
> developer commands over USB: an image to run from RAM, a module to load into
> RAM, and input events. The receiving code is part of the installed image.
>
> - It writes only SDRAM and L1 (through memory DMA).
> - It never writes NAND, OTP, or an I²C register.
> - The I²C allowlist and the S8 panel rules are compiled into every image as
>   today, and `./jimos check` checks images sent this way like installed
>   ones.
> - An image run from RAM must pass the gate's boot and panel checks in op1emu
>   (no install, so no NAND check). It is gone at the next power-on.

The risk is the same as installing an image, because a RAM image runs the same
code, and it is lower in one way: nothing persists, so power-cycling recovers.

## The gate and I²C (S8, resolved)

The emulator gate's panel compare counted every I²C write as panel traffic.
Since the owner's approval of 2026-11-30, it counts only the panel's devices:
the power manager (0x09) and expander 0x20. Other chips, the codec included,
are governed by S4's allowlist.

## Not in M3

- **Storage.** A user filesystem on NAND, USB disk mode, the `modules` folder, the
  unit resuming where it was after a power-off (the guide: saved on the fly),
  and the tape: four tracks of six minutes at 44.1 kHz/16-bit is about 127 MB,
  twice the SDRAM, so a full tape streams to NAND (M4's tape lives in RAM, short),
  saving patches and recordings. NAND is SAFETY.md's most guarded area (S3),
  so it is its own milestone with its own safety review and the owner's
  approval. Until then, modules arrive over USB into RAM, or are bundled into
  the firmware package (m4-modules.md).
- **USB MIDI and USB audio.** These come after the module platform. The
  diagnostic channel stays.
- **Variant A and the 400x200 panel.** They need owners of those units.

## Exit criteria

- On battery, the unit boots into JimOS and plays the sub engine from the
  keyboard through the speaker and the headphones. The encoders change its
  four parameters.
- The screen shows the battery level and whether it is charging.
- The power switch turns the unit off, with or without USB.
- A crash shows a crash screen, and `jimos crash` explains it.
- `jimos run` puts a new build on the unit in under 10 seconds with no hands
  on it, and `jimos log` streams its log.
- Every item is logged in docs/further-reading/experiments, and `./jimos check --device`
  passes.
