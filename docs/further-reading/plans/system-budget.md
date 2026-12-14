# System budget: how audio, UI and display share one Blackfin

**Status:** proposal, 2026-11-28. A sketch for the work after M1, so that M1's
choices do not paint us into a corner. Measured numbers come from the
experiments it cites and are simulator estimates (instruction-level, no
stalls, cache or SDRAM; docs/architecture.md) unless marked otherwise.
Decisions taken from this note get ADRs.

## The machine

| Resource | What we know | Source |
|---|---|---|
| Core | ADSP-BF524, 400 MHz (CCLK measured), no FPU, two 16x16 MACs | op1-sdk device measurement |
| Audio | codec at 44.1 kHz on SPORT0 (I²S, 32-bit slots); stock firmware uses 64-frame blocks (1.45 ms, about 580K cycles) | op1-sdk internals and performance |
| L1 | instruction SRAM at `0xFFA00000` (48 KB in the stock image's map), data banks A and B, scratchpad | op1-sdk; sizes to confirm against the BF52x datasheet |
| SDRAM | 64 MB | op1-sdk meminfo |
| Display | AMOLED, three panel variants: 320x160 (FE), 376x188 (rev 2), 400x200 (rev 1); stock draws a full RGB565 frame (stored rotated, 512-byte stride) at about 28.5 fps | Opus kit |
| Contention | ordinary RAM reads cost about 2x while the display sends a frame | Opus kit |

## Where the cycles go (proposal)

| Consumer | Budget | Evidence so far |
|---|---|---|
| Audio: engines, mixer, effects | ≤ 50% mean, ≤ 65% worst block | 16 sub voices 26.7% mean, 35% worst block (E9, simulator) |
| UI logic and drawing | ≤ 10% | full 320x160 redraw at 30 fps 3.4% (E10, simulator, L1 tiles) |
| Display transfer | DMA: about 0% CPU, 3–6 MB/s of SDRAM bandwidth | frame size times frame rate |
| Input, MIDI, USB, storage | a few % | not measured |
| Headroom | the rest | device measured (E11): 16 sub voices 26.8% warm, 29.8% inside TE |

Measured on the device (E11): compiled engine code in L1 runs within 1% of
the simulator, so the audio rows hold as stated. Hand-written kernels need
their own device check (the sine kernel ran 18% over), and code fetched
from SDRAM through a cold cache adds a fixed several thousand cycles a block:
audio code belongs in L1.

## Scheduling

No RTOS is needed for this shape of system; two interrupts and a main loop:

1. **Audio interrupt (highest priority).** SPORT DMA double buffer; one
   interrupt per block. The handler applies queued events, renders, mixes,
   and returns. It never waits, allocates or touches SDRAM-resident data.
   Its block size (32 or 64 frames) is a latency/overhead trade: E9's fixed
   cost is about 330 cycles per 32-frame block, so 64 frames saves little.
2. **Frame timer interrupt (low priority).** Paces the UI at 30 (or 60) fps
   and starts the display DMA. If the UI is late, a frame is skipped; the UI
   can never delay audio.
3. **Main loop.** UI logic, drawing, file I/O, USB. Runs whenever the
   interrupts do not.

Communication, all lock-free and single-producer single-consumer:

- **UI to audio:** an event queue (note, parameter and transport events with
  frame stamps), drained at the start of each audio block. Engines already
  apply parameters at control rate (32-frame ticks), so knob changes are
  smooth without per-event work.
- **Audio to UI:** published words (levels, playhead, voice activity) and a
  ring for scope data, written once per block and read by the UI without
  locking. The Opus plugin ecosystem settled on the same pattern.

## Memory placement

| Region | Contents |
|---|---|
| L1 instruction | audio interrupt, engine render kernels, mixer and effects (M1.2 budget: 16 KB of engine code; the sub engine is 5.2 KB) |
| L1 data | engine state (budget 16 KB; sub uses 1.9 KB for 16 voices), DSP tables (4.1 KB), audio block buffers, the audio stack, two display tiles (2 KB each) |
| SDRAM | UI code and data (through the caches), frame buffer, samples, tape, everything else |

Code reaches L1 instruction memory only through the boot loader or memory
DMA, never through core loads or stores ([l1-memory.md](../../hardware/l1-memory.md)).
If the data cache is enabled for UI data, the frame buffer must be uncached or
flushed before each DMA.

## The display pipeline

Three options, cheapest last:

| Option | How | Cost | Depends on |
|---|---|---|---|
| A. Full frame buffer (stock-like) | draw into a frame in SDRAM, DMA the whole frame to the panel | every redrawn pixel is a read-modify-write in SDRAM; 100–200 KB of DMA per frame | nothing new |
| B. L1 tiles, SDRAM frame | redraw only dirty 32x32 tiles in L1, DMA each to the SDRAM frame, DMA the frame to the panel | CPU never touches SDRAM for drawing; panel DMA still full frames | B is a superset of A |
| C. L1 tiles, straight to the panel | DMA dirty tiles directly into the panel controller's window | minimal traffic: only what changed | the controller accepting partial-window writes |

**Measured on the unit (E40, E41):** the core's uncached SDRAM traffic
(drawing or copying a canvas there) makes the Samsung panel's continuous
video DMA underrun, and the picture shifts. B, with tiles in L1 and copies
by memory DMA, is not just cheaper: it is required.

Recommendation: build B (it works whatever the panel is), and move to C if
the panel allows it. A retained scene (widgets that know their bounds) gives
the dirty tiles for free; most frames on an OP-1 change a few dials and a
meter, a small fraction of the screen.

Drawing primitives (E10): fill 0.55 cycles/pixel, coverage-mask blend 17
(naive C; 5–8 is realistic), anti-aliased line 36 per pixel touched. Glyphs
and icons as pre-rasterised coverage masks; dials and waveforms as
anti-aliased lines or masks; no general vector rasteriser on the device.

## Stereo

Per-voice stereo placement costs 15.7 cycles per voice-sample, 10% of the
sub voice (E9). That is cheap enough to be the default. Engines that do not
need it render mono and copy (the mono build path shows the saving). Width
for mono engines can come from a master effect at a fixed cost instead of a
per-voice one.

## Open questions and the experiments that answer them

| Question | Experiment | Risk if wrong |
|---|---|---|
| Hardware cycles versus simulator | answered (E11): within 1% for compiled code in L1 | none for compiled code; assembly kernels need a device check |
| Panel interface: parallel bus, which controller, partial windows? DMA or CPU in the stock firmware? | partly answered ([display.md](../../hardware/display.md)): PPI DMA, full 400x200 frames every time in TE-BOOT; registers on a CPU-driven bus; controller unidentified, partial windows unknown | pipeline C impossible; B still works |
| Does display traffic hurt audio if audio stays in L1? | needs hardware (M1.6 option A or C), with the display running | worst-block budget |
| Display power-up | TE-BOOT draws its menu, so its I²C writes (E3, already allowlisted) power the panel; confirm which ones | none if E3 covers it; otherwise new allowlist entries need provenance (SAFETY.md S4) |
| Aliasing above 5 kHz (E8) | 4-point polyBLEP in fixed point (its float reference matches 2x below 10 kHz): cost and droop | sound quality on high notes |
| Interrupt latency and the cost of the event queue | prototype in the simulator | small |
