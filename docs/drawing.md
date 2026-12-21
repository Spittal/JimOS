# Drawing JimOS screens: style and speed

The rules for drawing any JimOS screen, a module's own or the core's, learned taking Gears from a ragged 15-17 frames
a second to the panel's full 42 (experiments E164-E179) and approved by the owner (2026-12-07). Read this before you
draw anything. The UI kit (`jim/ui.h`, [issue #30](https://github.com/Spittal/JimOS/issues/30)) covers widgets, help and the OP-1's conventions; this
covers how pictures should look and what makes them fast. The two go together. How a screen behaves (what the
colours, clicks and keys mean) is [docs/ui-guidelines.md](ui-guidelines.md).

## Style: what the owner chose

**The UI kit is JimOS's look** (the owner, 2026-12-10). A page's values are the kit's blocks, a block an encoder
([issue #30](https://github.com/Spittal/JimOS/issues/30), "Blocks"), and a module's own drawing is the picture above them: give `visual()` and `show()`
and let the core draw the page, rather than a `draw()` that writes its own row of labels and values. Full art is the
exception, not a second style: an engine whose whole screen is its picture (Gears, Bricks) may own the screen with
`draw()`, and so may the system's own screens that aren't rows of encoders (the tape, the mixer, lists). Even then,
words and values on it come from the kit.

1. **Line art on black, anti-aliased, one drawing system.** Lines, curves and shapes are paths (`jim/path.h`): stroke
   or fill, smooth edges by exact area. No pixel-stepped lines, no second drawing system to maintain.
2. **Lines 1.1 to 1.9 px wide.** In `JIM_SUB` units (1/16 px): fine detail 18 (1.1 px), ordinary lines 22 (1.4 px),
   a part's outline 30 (1.9 px). `JIM_STYLE` is 24 (1.5 px). Thinner (0.8 px) faded into the panel.
3. **Colour means encoder.** A part of the picture is drawn in the colour of the encoder that changes it: blue, green,
   white, orange (the OP-1's). Use bright tints of them for lines on black (Gears: `JIM_RGB(0x5b, 0x8d, 0xff)` blue,
   `0x1f, 0xe3, 0x9a` green, `0xee, 0xee, 0xee` white, `0xff, 0xa6, 0x00` orange).
4. **Depth by a faded tint of the part's own colour** (about 0.375 of it over black), not grey: dark grey all but
   vanished on the panel.
5. **Simple over detailed.** Gears: three spokes not six, plain walls with no edge lines, two resonance rings not
   three, a few sparks not seven. The owner preferred the simplified picture, and it was faster.
6. **Turning a control changes only its part.** Nothing else dims; no pop-up label for what the picture already shows
   (Gears dropped the wave's name). The screen just responds.
7. **Continuous changes fade, they don't pop.** When a parameter adds or removes something, its opacity follows the
   value across its step (Gears: the last gear fades 0 to 100 % as the cutoff rises, then the next begins).
8. **Motion follows the sound, not the keys.** Drive animation from what is heard (the module's own output level, the
   sounding voices' pitches weighted by their levels), never from key presses: a key held over a silent envelope moves
   nothing. Smooth what drives motion over about 0.2 s (detuned oscillators beat 10 dB several times a second; followed
   raw, the picture lurches). Respond exponentially along decibels and octaves: slow for quiet and low, faster and
   faster as it gets louder and higher. Stop when the sound stops.
9. **Nothing shimmers.** A moving shape's points are fixed to the shape and move with it. Sampled at fixed screen
   angles while the shape turned under them, Gears' teeth flashed in and out. Where a shape has edges (a square
   wave's), put points on them.

## Isometric: the look of Bricks and the stack

The owner (2026-12-11): "I really like that look", for the synths' own screens; "fun and stylized". Gears, Fabric, Moon
and Sink follow Bricks and the stack page (E366); Hot Tub and Toad did too, until the owner chose a portrait for each
(E367, E368: "A portrait", below). `jim/iso.h` holds what they share:

- **One projection:** x down to the right, y down to the left, z up; screen x = x - y, screen y = (x + y) / 2 - z. A
  square on the floor is a diamond twice as wide as high, a circle of radius r an ellipse 1.41 r by 0.71 r. Something
  falling falls straight down the screen.
- **Solid things, lit from the left:** a face is filled opaque (`jim_fill_path_solid`, its edge under the outline) in
  a faded tint of its part's colour: the top the brightest, a face toward the left 5/8 of it, toward the right 3/8;
  then outlined in the colour itself, 1.4 px. `jim_iso_draw_box` does a box. A round thing is a prism: a face a side,
  shaded round from the left.
- **A thing on black:** on its own plate or floor, the picture's middle near the
  screen's (a 2:1 diamond 200 px wide is 100 high: the art's 136 rows decide the size). Under the kit's blocks the
  picture has about 60 rows: a block 80 px wide (Moon).
- **Drawn back to front:** what is further from the eye (smaller x + y, then lower) first; nothing is sorted at run
  time that the scene's layout already orders.
- **Isometric is the point of view and the light, not blocks** (the owner, on a toad built of boxes: "I don't mean
  voxel art"; "it looks like it's on a platform in space"). A made thing may be boxes (a tap, a loom); a living thing
  stays round and looks like itself (tones of its own colour, the light on top, shade down its right). A place
  fills the picture; only a thing stands alone on black.
- **Characters are welcome** (Bricks' hand): in colours of their own, never an encoder's, moving only with the
  sound.
- **A portrait** (Hot Tub's cat, E367; the owner, 2026-12-11, after two isometric tubs: "more stoic, and more depth, a
  little more realism"): one creature close and from the side, filling the art, in flat tones like a woodblock print
  (three greys of one coat by where the light falls, a bright edge down the lit side, a dim one behind), no fur lines.
  Its shapes are smooth curves through a few points (a table of points and `jim/spline.h`). Here
  the controls are the character itself, each still in its encoder's colour where it has one to show: the green in
  its eyes, blue whiskers, white ripples (the lo-fi shuts its eyes and has no colour to show). Work the look out as an SVG first and show it; port it when it is right.
  A portrait may have a painter's manner (Toad's frog, E368, after late Picasso; the owner: "weird porportions", "the
  parameters can change the proportions"): the creature bigger than the screen and off its edges, colour in loose
  patches that do not keep to the lines, one black brush line over it, thick and thin (pieces of a curve gathered by
  width, a path a width: toad/screen.c). There the controls bend the face itself, and the sound opens the mouth.

## Speed: what the measurements showed

1. **The panel refreshes 42.3 times a second: a frame is 23.7 ms**, not 60 (E179; changing the panel's timing is off
   limits, SAFETY.md S8). The core locks frames to the refresh: every 1, 2 or 3 refreshes (42, 21, 14 a second), the
   same number frame after frame, so motion is even. Audio takes 20-30 % of the processor and getting a frame to the
   panel about 5 ms, so **aim for under about 15 ms of drawing** to run at 42. Over it, the lock steps to 21 cleanly.
2. **Draw the whole screen once a frame in `draw()`, through the drawing calls.** The core writes your calls into a
   list and plays it into strips in fast memory, swaps two frames on the refresh and chooses the rate. Don't keep a
   picture of your own (the core's kept pictures were built and deleted: art that moves is redrawn every frame anyway,
   and drawing it in slow memory cost more than drawing it in the strips).
3. **Cost goes with the number of line pieces, not their width or length.** Gears' lines 1.4x thicker cost almost
   nothing; dropping one extra outline per gear saved more. Every circle or outline traced costs its whole piece count:
   trace a shape only as often as it really needs (Gears traced each gear's ring four times: walls, an edge line, the
   black top, the rim; three now, without the edge line).
4. **A curve costs several straight pieces.** A spline through points a few pixels to some tens apart looks the same as
   two straight pieces a stretch (`jim_spline_lines`, `jim/spline.h`): Hot Tub's frame fell by 30 % on that alone (E370).
   **Use as few segments as still look round:** about 16 for a small circle, 28-32 for a large one, 6 points a gear
   tooth (at 4 the teeth turned to zigzags). Look at it at 3x and on the unit, then stop adding.
5. **Strokes up to 2.5 px wide take the fast path** (each segment blended straight onto the pixels as runs, E170,
   E174). Filled paths cost several times more per area: use a fill only to hide what is behind something (Gears' black
   gear tops, about 4 of its 26 ms before the simplification). Where a stroke covers the fill's edge (a top under its
   rim), fill it with `jim_fill_path_solid`: opaque, the pixels whose centres are inside, no edge shading, and about a
   third of the cost (E180). Wider strokes go through the filler too. A wide line of many pieces is far cheaper as two or
   three strokes of 2.5 px side by side (Toad's brush: 12.9 million simulator cycles to 3.5, E370); a wide path over
   the whole screen is walked again in every strip (its parts beyond a strip passed over, E385: half the cost, not all). Plain rectangles (`jim_fill`) are cheap:
   backgrounds, bars, blocks; one rectangle for many equal columns beats a column each (Gears' walls, E180).
6. **Don't draw what doesn't show:** a part hidden behind another, off the screen, or below an opacity of a few
   percent. (Which strip a shape falls in is the core's business: it skips them there.)
7. **Never time anything by counting frames.** The frame rate is 42, 21 or 14 and changes with the load: use time
   (the audio's frames, or the core's clock). `jim/anim.h`'s tweens and springs go by time.
8. **Keep big arrays out of `draw()`'s stack: make them static.** `draw()` runs inside the present, on the unit's 4 KB
   stack, which the audio interrupt shares. Gears' point rings on the stack overflowed it, a crash (E170); help's line
   tables left 128 bytes free (E179). A few hundred bytes of locals is the most to allow.
9. **Repeating features moving faster than about half a feature a frame strobe.** At 42 frames a second that is
   about 21 a second (Gears' teeth: the driver's speed is capped at 1.5 turns a second). Faster, the eye loses them
   and they seem to stutter or run backwards.
10. **Measure on the unit.** `jimos log --target device` prints a `display: frames` line every 10 s: frames, the
    present's mean time, and drawing split into the list written (your `draw()`), played into the strips, the blocks'
    checksums and copies, and the key reads between strips (about 0.1 ms a frame since E181: they no longer wait on the bus); `os: frame wall us mean/max` every 10 s, what the lock goes
    by (42 a second needs the mean under about 21 ms and no frame over 23.7); `frames a second: N` when the lock
    changes rate; `stack: least free bytes` (keep it over about 400). The simulator's cycle counts (`bench/`) rank changes, but the unit runs drawing about 1.3-1.5x their
    figure, and memory-placement tweaks that looked good there gained little; doing less work gained the most.

## A checklist for a new screen

- Values in the kit's blocks (`show()`), your picture above them (`visual()`); `draw()` only for full art.
- Strokes 1.1-1.9 px in the parts' encoder colours; fills only to hide things; rectangles for blocks.
- Every curve at the fewest segments that look smooth at 3x; no extra tracing; nothing drawn that can't be seen.
- Turning a control changes its part only; things appear and disappear by fading.
- Motion from the sound, smoothed, exponential; no frame counting; under the strobe speed.
- No large locals in `draw()`.
- A session in `tests/ui/` with goldens looked at; on the unit, the `display: frames` line under about 15 ms of drawing
  for 42 a second, and the stack's least free over about 400 bytes.
