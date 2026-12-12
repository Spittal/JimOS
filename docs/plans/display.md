# The screen drawn whole: one draw a frame, only the changes sent

> **Note (2026-12-12).** `bench_os_draw` (the strips alone) is removed; `bench_os_frame` measures a page's frame the unit's way (two lists, strips kept) against the frame drawn whole, and no longer the superseded ways (direct strips, one list, E199 alone). The figures below stand as measured then.

> **Note (2026-12-09; ADR 0020, section 3).** `JIM_FLAG_KEEPS_SCREEN` below was planned as a descriptor flag and
> isn't built. Modules have no flags now (a type and capabilities: docs/modules.md, "The manifest by type"), so
> it would come another way.

**Status:** a new direction, measured (2026-12-06, platform lane; E164). Stage 0 (E160) showed a whole canvas in
SDRAM is slower than the strips. A **list** isn't: a screen is drawn in one call into a list of its drawing calls
(`jim_list`, core/gfx), and the list is played into each strip in L1. Same pixels, and on the unit the tape's present
fell from 7.9 to 5.1 ms, Gears' from 6.4 to 4.8. The owner: "one draw per frame makes SO MUCH more sense, then the
core basically handles the 'how'".

## The direction (2026-12-06)

The module says **what** is on the screen, once a frame; the core decides **how** it reaches the panel.

1. **One `draw()` a frame, written down** (E164, measured). The core plays the list into its strips; a module never
   sees them, so the hand-written row tests can go, and the state is read once. The number and size of strips become
   the core's choice. The simulator plays the list too, so its goldens are the unit's frames.
2. **A drawing API for line art**, in the manner of norns' (move, line, curve, arc, then stroke or fill; width, caps,
   joins), on svg.md's anti-aliased filler. Compiled SVG art becomes the same calls in the list.
3. **Two panel frames, swapped on the refresh** (stage 3 below), locked at the panel's 42, or 21, or 14 a second (E179;
   60 was assumed, the panel refreshes at 42.3): no half-drawn frame. Done (E169, E179).
4. **Kept pictures from the core** (a cached layer for still art), replacing Gears' own 85 KB buffer. Built (E166),
   then deleted (E170): art that moves is redrawn every frame anyway, and drawing it into a kept picture in SDRAM was
   slower than drawing it into the strips in L1. One way to draw: `draw()`, once a frame.

## What the unit said (stage 0)

- **Strips win on this hardware.** The tape rolling: 7.9 ms a frame in strips; 8.5 ms drawn whole at best (each strip
  then read through L1), 16 ms with the blocks copied straight from SDRAM, 15.8 ms in a write-back page. Gears with 8
  notes: 6.4 ms against 16.5 ms. Still pages redraw slower too (the mixer 1.2 ms -> 3.3 ms).
- **Why:** a pixel written to SDRAM costs more than the walks save (the tape's drawing fell only from 5.5 ms to
  4.1 ms), and the finished picture has to be read back out of SDRAM for its checksums and copies (1.9 ms a frame
  through the cache at best). A whole screen (102 KB) can't be in L1 (the strip buffer has 16 KB).
- **The frame gaps are even already** (31/33/37 ms with the tape rolling): the tape's and sampler's choppiness isn't
  uneven or slow frames. What is left of the hypotheses below: whole-pixel steps (3) and half-drawn frames (4).

**The goal (the owner, 2026-12-06): 60 frames a second, locked to the panel's refresh.** E179: the panel refreshes at
42.3 Hz (23.67 ms: the stock application's frame sync, timer 1 at 90,180 PPI clocks of 80 MHz / 21, E23; the unit
measures 23,672 us), so the panel's own rate, 42, is the ceiling; changing its timing would be a new panel write
(SAFETY.md S8). A screen updates every refresh, or every second or third (42, 21, 14), never in
between; it steps down when its presents don't fit with headroom or the audio load is high, and back up only after
staying under for a while. The audio always comes first (it is an interrupt; the screen gives way). This is stage
3's work: two frames, swapped on the refresh.

**What still stands, and what it would take:**
- *One call a frame for a module* (the contract, the row tests, state read once) needs the walks made cheap another
  way: the core calling `draw()` once into a list of what to draw (spans or commands), played into each L1 strip.
  Unmeasured; the benchmark to write first is a recorded tape page replayed 8 times.
- *Sub-pixel edges for the tape* (hypothesis 3) needs none of this: the tape's own, with the anti-aliased filler.
- *Whole frames on the panel* (stage 3: two frames swapped at the panel's refresh; hypothesis 4) doesn't depend on
  whole-screen drawing either: the strips' copies can go to the frame not shown. The manual and TE's traces first
  (SAFETY.md S4).
- *Regions* (the bar ticking without the module's redraw) are the core's and work with strips.

**Asked (the owner):** "we optimize the display to redraw only what's changed, and now draw on 20 pixels doesn't
actually fit the paradigm that we want for things like gears or the eventual belt... the sampler and the tape has
always kind of been a little bit choppy."

## Summary

- **Today** the unit calls every screen's `draw()` eight times a frame, once for each 20-row strip, and copies a strip's
  32-pixel blocks into the panel's one frame when their checksums change. Nothing drawn is kept between frames.
- **It was right for its day.** The strips answered two problems of 2026-11-30: the core's own SDRAM traffic shifted
  the picture (E40, E41), and 32 x 32 tiles walked the scene 50 times a frame (E87, E89). The first has since been
  fixed at its root: DMA goes before the core on SDRAM (E103) and the data cache is on (E156).
- **It costs more than it saves on busy pages.** Measured in the simulator (`bench_os_frame`): the tape's page costs
  3.3x as much drawn in eight strips as drawn once, the mixer's 2.7x, the drum synth's 1.9x, Gears' 1.6x.
- **The plan:** the core keeps one whole-screen picture. A screen is drawn in one call a frame. The core sends the
  panel only the blocks that changed, then (a later stage) swaps between two panel frames so no frame is shown half
  drawn. A module that wants to can keep its pixels and touch only what moved.
- **Stage 1 needs no ABI change** and is small: `jim/hal.h` already lets the platform choose how the scene is drawn
  (the simulator draws it whole today). The unit can be tried on it and switched back.

## How a frame reaches the panel today

1. The shell's frame clock (`os.c`, 33 ms) marks the scene dirty: an input, a module's `animating()`, a moving icon.
2. The module's `idle()` runs once (ABI 3).
3. `jim_hal_present()` on the unit (`hal_op1.c`, `present_rows`): for each of 8 strips, `jim_os_draw()` draws the
   whole scene clipped to a 320 x 20 canvas in L1; the encoders are sampled; each 32-pixel block is checksummed and,
   if it changed, copied by memory DMA into the panel's frame, which is stored rotated.
4. The panel's video DMA reads that one frame continuously, while the copies land in it.
5. A present's time stretches the frame clock, so drawing takes at most a quarter of the main loop (E89).

The simulator does step 3 in one pass into one canvas.

## What's wrong with it

| Problem | Evidence |
|---|---|
| **The scene is walked 8 times.** Whatever a screen does outside the strip's rows is paid 8 times: placing, loops, text measuring, the UI kit's layout | `bench_os_frame`, simulator cycles a frame, 8 strips / whole: tape 1,077 K / 323 K; mixer 523 K / 193 K; drum synth 726 K / 378 K; Gears (its art copied) 202 K / 126 K |
| **Every screen is written for strips.** Over a dozen places in six modules test the canvas's rows by hand (the list below); a new module's author has to know to | the audit below; E87, E110 each found a page made slow by not doing so |
| **Nothing persists.** A screen that wants to redraw only what moved must keep its own picture: Gears asks 85 KB and draws in `idle()`, and `draw()` copies it into each strip, which is checksummed and copied again | `modules/gears/gears.c`, `screen.c` (E157) |
| **A frame is never shown whole.** Changed blocks land in the live frame strip by strip over the 3-6 ms a present takes, while the panel reads it | `op1_display.c`: one frame, "streamed continuously"; the stock firmware keeps two frames (op1-sdk's notes, docs/research) |
| **The state can change under a frame.** `draw()` reads the module's state 8 times over those milliseconds, and the audio interrupt writes it between | `module.h`: "process() may interrupt it"; the tape reads its position in each call |
| **The simulator can't show any of this.** It draws whole, so the goldens are of a frame the unit never draws that way | `hal.h`, `platform/sim` |
| **The module contract doesn't say it.** `module.h`'s `draw` doesn't mention strips or repeated calls | `module.h`, at `draw` |

**What it does well, and must keep:** a page that doesn't move costs under 1 ms a frame (E89), because unchanged
blocks aren't copied. Drawing in L1 is fast. The plan keeps the first and has to earn back the second (the risk
below).

**What others do.** The stock firmware redraws the whole frame into a back buffer and swaps, about 28.5 times a
second. Opus gives a plugin one call a frame and the whole back buffer. A module developer coming from either expects
one call and a whole screen.

## The tape and the sampler: "a little bit choppy"

Measured, one cause; the rest are **hypotheses** the trial should confirm or drop.

1. **Measured: the strips.** The tape's page is the most expensive in the benchmark, 1.08 M simulator cycles a frame
   in strips against 0.32 M whole. It redraws all eight lanes, the ruler, the loop and the icons in every strip call
   and clips most of it away. On the unit, moving screens present in 4.6-6.4 ms (E151). The sampler's waveform is 300
   fills in each strip that crosses it (E110).
2. **Hypothesis: uneven frame times.** A frame is drawn when a main-loop pass finds 33 ms gone, so the gap between
   frames varies with the passes (the storage's steps, key reads), and it isn't tied to the panel's own refresh. A
   present over about 8 ms stretches the clock itself (E89's pacing).
3. **Hypothesis: whole-pixel steps.** At the tape's starting zoom (8 s across about 295 pixels) the lanes move 1.2
   pixels a frame: one pixel, one, two, one. Uneven gaps make it worse. The sampler's playheads step the same way.
4. **Hypothesis: half-drawn frames.** The scrolling lanes change most blocks every frame, so the panel often reads a
   frame with new strips above old ones.

**Changes for them**, in the stages below: stage 1 removes cause 1 without touching their code. Stage 3 (a steady
clock from the panel, frames swapped whole) addresses 2 and 4, and gives `draw()` the frame's time so the tape can
place its lanes for the moment the frame is shown. Cause 3 is the tape's own: draw the takes' edges and the playhead
at sub-pixel positions with the anti-aliased filler (svg.md), once 2 is fixed and if it still shows.

## The design

**One picture, kept.** The core owns a whole-screen canvas, landscape, RGB565: 102 KB for 320 x 160 (160 KB for the
400 x 200 panel), in cached SDRAM. `jim_os_draw()` is called once a frame with it.

**Only the changes are sent.** After the draw, the platform compares 32 x 20 blocks with what the panel holds
(checksums, as today) and copies the changed ones by memory DMA, which also does the rotation. The copies run back to
back after the frame is complete, not spread through the drawing. Drawing calls mark the blocks they write (a bit a
block, in `core/gfx`), so untouched blocks aren't even checksummed.

**Regions.** The shell knows the module's area, the bar and its own overlays (help, pop-ups). A change to one redraws
that one: the battery ticking no longer redraws the module's screen. This replaces `os.changed`/`os.partly` and
`jim_hal_present_area` (E68), which round an area to strips and blocks.

**The module's contract (ABI 8).**
- **By default nothing changes for a module's code:** the core clears the module's area, then calls `draw()` once
  with a canvas of the whole screen. A module written for strips still draws correctly (a canvas is a canvas).
- **`JIM_FLAG_KEEPS_SCREEN`:** the module's pixels are left as it drew them. `draw()` is told when it must repaint
  everything (first shown, after an overlay or another page covered it) and otherwise touches only what moved. This
  is what Gears' art buffer and the SVG art runtime's static layer do today by hand.
- **`draw()` is given the frame's time** (the moment it will be shown), and is called once: the state it reads is one
  moment's.
- **`idle()` stays** for work that isn't drawing (an FFT). Drawing art in `idle()` is no longer needed.
- `module.h` says all of this where `draw` is declared.

**Two panel frames, swapped (stage 3).** The copies go into the frame the panel isn't reading, and the panel's DMA is
pointed at it between refreshes, so every frame shown is whole. A block changed in one frame is copied into each of
the two in turn. The frame clock comes from the panel's refresh, not the main loop's passes. This needs the manual
(HRM rev 1.2 ch. 6: autobuffer mode p6-12, continuous transfers and double buffering p6-56; the PPI's chapter for its
frame sync) and TE's own behaviour as
evidence before any register write that TE-BOOT's path doesn't make (SAFETY.md S4): the stock application keeps two
frames, and how it switches is to be read from its register traces first.

**The simulator** draws as the unit does, so a golden is a frame the unit shows.

## The risk: drawing in SDRAM

The strip is in L1, about ten times faster than SDRAM (docs/memory.md). A whole-screen canvas doesn't fit L1 (102 KB;
all four data banks are 64 KB). With the data cache on, SDRAM's pages are write-through (E156): reads are cached,
every write still goes to SDRAM. So pixel writes get slower while the scene's walks drop to one. Which wins isn't known:
the simulator has no memory model, and Gears' art, already drawn in SDRAM, hasn't been measured on the unit (E157,
"Left").

Stage 0 measures it. If writes dominate, the options, in order: a write-back descriptor for the canvas's page, flushed
before the copies (PRM rev 2.2 ch. 6); the bar and other small, busy regions drawn in L1 and copied (the strip buffer
is still there); the whole plan dropped for strips with a per-frame draw list. E103's rule holds either way: the
panel's DMA goes first, so the picture can't shift.

## Stages

Each ends with numbers. Stage 0 gates the rest.

**0. The trial on the unit** (Platform lane; a diagnostic image, nothing installed).
- **Baseline today,** on five pages (the shell's synth page at rest, Gears with 8 notes, the tape rolling with
  takes, the sampler with a sample and notes held, the mixer): a present's time and its drawing share (the 10 s line
  has them), blocks copied, and a new figure: the gap between frames, shortest, mean and longest, over 10 s.
- **`jimos-os-whole`:** `present_rows` draws once into a canvas in cached SDRAM, then checksums and copies blocks as
  now. The encoders are sampled by the core calling a HAL hook between the scene's parts (today: between strips,
  E91; a flick mustn't be lost in a 3 ms draw).
- **The same figures,** audio late, `ppi`, `dmiss`. Gears with its art buffer, and with `draw()` drawing straight
  into the canvas (a two-line trial change, not merged without the Gears lane).
- **The gate:** whole is no slower than strips on the shell's page at rest and faster on the tape, the mixer and
  Gears; 0 late; no PPI underrun. If not, the write-back variant, then stop and report.

**1. The unit draws whole** (Platform, with Core for the key-sampling hook). No ABI change. `idle_scratch` keeps the
old strip buffer (E101; the path filler's cells, svg.md). The simulator gains `present strips` to draw a session in
strips on request, so `test_os_tiles`'s promise (any tiling equals whole) stays tested as clipping.

**2. The kept screen** (Core and UI kit; ABI 8, approved). Regions, the dirty bits in `core/gfx`,
`JIM_FLAG_KEEPS_SCREEN`, the repaint flag and the frame's time in `draw()`, `module.h`'s text. `jim_hal_present_area`
goes. Every in-tree module is rebuilt and its session goldens must not change.

**3. Whole frames on the panel** (Platform; the manual and TE's evidence first). Two frames and the swap: done (E169).
The frame clock from the panel: done (E179). Every page measured again under it (E180): the tape, the mixer and help at 42; the shell's pages and the drum page redraw only when something changes; Gears at 42 with every part showing and a note; with a four-note chord 21, then 42 once the encoder reads between strips stopped waiting on I2C (2.4 ms a frame, M3.7, E181). The sampler page at 42 while anything changes, about 3 ms a frame (E181).

**4. Clean-up, module by module** (each module's lane; none is urgent, all are deletions):

| Where | What it does for strips | After |
|---|---|---|
| `platform/op1/src/hal_op1.c` `present_rows` | the strip loop, keys between strips, `sums`/`copied` a strip | one draw, then blocks (stages 1-3) |
| `core/os/src/os.c` `changed()`, `os.partly`, `paced()` | an area rounded to strips; the frame clock stretched by a present's time | regions; the panel's clock (pacing stays as a guard) |
| `core/gfx/src/gfx.c` `jim_text` | skips rows outside the canvas (E87) | stays: it's clipping |
| `core/ui/src/logo.c` | "most tiles miss it" (E87) | stays: clipping |
| `jim_ui_set_recording(0)` on the unit (E87) | the record was a string copy a widget a tile | may come back on, if anything on the unit wants it |
| `modules/gears/` | 85 KB of art in big memory, `idle()` drawing it, `gears_copy_art`, four `jim_canvas_rows` tests, `segment()`'s and `wall()`'s row tests, `in_rows` | `JIM_FLAG_KEEPS_SCREEN`: draws straight into the screen; the art buffer, the copy and 24 bytes of state go (the Gears lane) |
| `modules/tape/tape.c` | six row tests round the lanes, loop and marks (lines 1731-1910) | deleted; its position read once; later the frame's time and sub-pixel edges |
| `modules/sampler/sampler.c:625`, `drumsampler.c:658` | the waveform's 300 fills guarded a strip (E110) | the guard deleted; the waveform kept on screen and only the playheads redrawn (`KEEPS_SCREEN`) |
| `modules/recorder/recorder.c:356`, `modules/library/library.c:367` | the same guard | deleted; the same |
| `core/gfx/src/shapes.c` | a segment rejected against the canvas before any division | stays: clipping, and cheap |
| `tests/test_os_tiles`, `bench/bench_os_draw.c` | tiles equal whole; the strips' cost | kept as a clipping test; `bench_os_frame` has both |
| AGENTS.md "Writing a module" (then "Adding an engine" 5-6), `module.h` | no word that `draw()` runs 8 times | the contract written down (stage 2) |

**5. The art runtime** (svg.md's stage 3) sits on stage 2: a scene's still parts are drawn once into the kept
screen, its moving parts each frame. No module keeps its own copy of the screen.

## Measurements so far

`bench/bench_os_frame.c`, Blackfin simulator, cycles a frame, each page drawn in full four times each way. Simulator
cycles have no cache or SDRAM model: these show the walks' cost, not the unit's time. The pages are reached by key
presses in the benchmark and not looked at there (the simulator has no screen); the figures differ a page, as
expected.

| Page | 8 strips | Whole | Strips over whole |
|---|---|---|---|
| Gears, at rest or turning (`draw()` copies its art) | 202 K | 126 K | 1.6x |
| the tape, a take, stopped or rolling | 1,077 K | 323 K | 3.3x |
| the mixer | 523 K | 193 K | 2.7x |
| the drum synth, two keys held | 726 K | 378 K | 1.9x |

Not measured here: the sampler with a sample (the benchmark has no storage), anything on the unit.

## Notes

- **The Gears bugs the owner sees when turning encoders** weren't reproduced: each encoder turned in the simulator
  drew clean pictures. They may be half-drawn frames (the dimming changes the whole screen at once) or a slowed frame
  clock; that is a guess. Stage 0's baseline on Gears, with the owner saying what they look like, comes first.
- **Screenshots from the unit** (request 7) read the frame while it may be redrawn (E64). With two frames they read
  the one shown, whole.
