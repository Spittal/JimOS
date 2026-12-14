# The UI kit: one look and feel for every module

**Status:** plan, 2026-11-30, from the owner's direction. Modules should look
and behave alike, and developers shouldn't redraw a dial from scratch. Every
module's screen is built from one public library, `core/ui` (`jim/ui.h`),
drawn with `core/gfx` (`jim/gfx.h`).

**How pictures should look, and what makes them fast on the unit: [docs/drawing.md](../../drawing.md)** (the owner,
2026-12-07). Where this plan's older notes disagree with it (dirty tiles, 30 or 60 frames a second, lines without
paths), drawing.md is current.

## Why a kit, not just drawing primitives

- **Consistency.** The OP-1's charm is that every screen speaks the same
  language: the four encoder colours, where values sit, what shift does. The
  kit carries those rules, so a module gets them by default and has to work
  to break them.
- **Speed for developers, and for agents.** "An envelope bound to blue and
  green, a waveform above" should be a few lines, not a renderer.
- **Testability for free.** Every kit widget records its name, value and
  bounds as it draws. That's what `jimos ui --json` reads
  (developer-experience.md), so a module's screen is testable as data without
  the module writing any test hooks.
- **Help for free.** A widget bound to an encoder already knows what that
  encoder does. Holding help draws that, the same way everywhere.
- **Performance in one place.** The kit draws through dirty tiles and L1
  buffers (system-budget.md, M3.13). A module that draws its own pixels gets
  the same canvas, clipped to its area, and the same dirty-tile tracking.

## Flexible by design: a kit, never a cage

The owner's direction (2026-11-30): part of the joy of the original firmware
is its visuals, the playful animated screens that make each engine feel like
an object. The kit must never stop anyone from making something wholly their
own. So:

- **Every layer is optional.** A module can use the kit's widgets, mix them
  with its own drawing, or own its whole area and draw every pixel itself.
  Raw canvas access (`jim/gfx.h`, and the pixel buffer behind it) is a
  first-class API, not an escape hatch.
- **Animation is built in.** Any screen can ask for frames (30, later 60 a
  second) and gets each one with the time and the frame's delta. Easing,
  tweens and spring helpers come with the kit, for those who want them.
  A still screen asks for nothing and costs nothing.
- **Custom widgets are equal citizens.** A module's own widget implements the
  same small interface as the kit's: draw, its bounds, optionally its encoder
  binding and help. It's recorded the same way (`jim_ui_note`), so custom
  visuals stay testable and keep help working.
- **Graphics beyond rectangles.** Anti-aliased lines and circles (lines, polylines and polygons: E157), bitmaps and
  sprite sheets with alpha (coverage masks), palette and colour tricks,
  offscreen layers, and blitting with clipping. A module can ship its own
  art as data.
- **The theme is a starting point.** Colours, fonts and spacing are
  overridable per module. Only the encoder-colour meaning (blue first,
  orange last) is a convention we ask everyone to keep, because it's how
  the hardware reads.
- **Budgets, not bans.** Drawing has a per-frame CPU budget (system-budget.md:
  about 10% for the UI). `jimos top` and the live meters (M3.8) show what a
  screen costs, so ambitious visuals are measured rather than forbidden.
  Audio always wins: a late frame is dropped, never the sound.
- **Showcase it.** One of the first modules should be deliberately playful
  and fully custom-drawn, to prove all of this, and to be what people copy
  when they want to make something beautiful.

## The safe area

Panels drive pixels their bezel hides, like a TV's overscan. On the Samsung
unit that's the right column and about the bottom 15 rows (E35, E39). The
platform tells the core the visible rectangle, and the kit lays every widget
out inside it (`jim_ui_safe`). Custom drawing may still use the whole canvas.
In the simulator, `expect visible` fails a screen that puts a widget under
the bezel, and `screenshot ... bezel` shows what the user would miss.

## Blocks: the default look

The owner (2026-12-07): the metronome's cards became the default look for simple synths, effects and everything else
on the core's standard page. `jim_ui_block_draw`, `jim_ui_blocks` (`jim/ui.h`).

- **A block is one encoder's control:** a strip of the encoder's colour along its top, the label small and dim, the
  value large in the encoder's colour (small when it doesn't fit), and a gauge along the bottom that suits the value:
  a bar, a bar from the middle (a depth), a slider (a tempo), dots (a count), a dot picked (a choice), a staircase (a
  level), or a line of text (a groove's name). An encoder that does nothing there gets an empty block, faint.
- **Four make a row,** blue to orange, and a page is two rows, each half the space above the bottom bar.
- **With a picture** (a module's `visual`, ABI 7 amendment), the picture is the top row and the encoders' blocks the
  bottom one; holding shift puts the shift layer's blocks in their place.
- **Without one,** the encoders' blocks move up and the shift layer's sit below them, dim. Holding shift swaps them
  over: the shift row lit, the top one dim.
- **The core builds the page** from a module's parameters: a choice shows its name, a value 0-100, unless the module
  says it better with `show` ("0.9 hz", "1/4"; how an endless parameter shows a value at all). A modulator's white and
  orange are the host's: its target and the target's parameter, with that parameter's value as the gauge.
- **A module that draws its own screen** uses the same blocks (`jim_ui_blocks` with its own descriptions, its picture
  above): the metronome does, with shift tracked through `JIM_MKEY_SHIFT`.
- The record: `blocks` ("main" or "shift": the row the encoders reach), `block.encN` and `block.shift.encN` (each
  block's value) with `.label`; the core's page also keeps `encoder.encN` (0-100) and `label.encN` for the row the
  encoders reach, as the old bars did.

The LFO is the example of a picture (tests/ui/lfo.jss): the wave scrolls right to left past a red line, where it is
now, the faded shape behind at full depth; synced to the tempo (green's click), the beats and bars scroll past with
it.

## Layers

| Layer | What | Where |
|---|---|---|
| gfx | pixels: canvas, fill, lines, text, coverage-mask icons; fonts | `core/gfx` |
| ui: widgets | label, value, encoder bar, dial, meter, waveform, envelope, list, slider grid, keyboard strip, the help overlay, and the stack (an editable list of modules with CPU costs and budget warnings, for LFOs and effects) | `core/ui` |
| ui: layout | the screen's regions: header (module name, mode), body, encoder row, status; a grid so widgets line up across modules | `core/ui` |
| ui: binding | a parameter bound to an encoder: turning, acceleration, shift for fine steps, value formatting (Hz, dB, ms, notes), help text | `core/ui` |
| ui: theme | the encoder colours (blue, green, white, orange), the palette, spacing and fonts, as named constants | `core/ui` |
| ui: record | what was drawn, as data (`jim_ui_*` queries) | `core/ui` |

## Conventions to write down (docs/design/ui-guidelines.md, with the kit)

- Encoder colours mean position, never anything else: blue first, orange last.
  The four are **blue, green, white and orange**; the fourth is never called
  red, in code, docs or on screen (the owner, 2026-12-02).
- **Help shows controls as icons, not words** (the owner, 2026-12-02, E100;
  `jim_ui_hints`):
  - each line is shift's up arrow (when held), the encoder's icon, then a
    word or two;
  - a turn is a disc in the encoder's colour with arrows going round it; a
    click is the disc with rays bursting off it;
  - both move a little while shown.
- **Help runs left to right:** a line per control, in encoder order (blue,
  green, white, orange), each encoder's turn before its click. A control's
  shift variant sits on the same line, after shift's arrow. Then the keys,
  each as its icon (E104): a key cap with its mark (in, out and loop in green,
  the tape tricks in orange, lift, drop, split...), bursting like a click. The
  T keys sit in a row along the bottom, as numbers ("1: sound", shift's
  below), never "T3". Notes (a module's `help` lines: what it is, how to
  play it) come last, as text, with a gap above them. The title, small, says where
  the cursor is ("synth / sub", "effects / drive", "settings / screen
  timeout").
- **Every icon moves, everywhere** (E104): while any icon is on screen the
  shell draws frames; a page without icons draws none.
- **Orange scrolls every list** (the owner, 2026-12-02: that's where the
  hand is while playing): help that doesn't fit, settings, the effects lists,
  the sound browser's columns (the owner, 2026-12-03: blue and green don't
  scroll them). Shift + orange moves an effect in its list.
- **Effects and modulators are stacks, alike** (the owner, 2026-12-03): T3
  and T4 each show the one shown last (or an empty state prompting shift + 3,
  shift + 4); shift + the key opens the list; on its "add new" row the list
  splits into two columns (`jim_ui_columns`), what can be added beside it: an
  orange click enters it, orange scrolls it, an orange click adds, a blue
  click goes back. Shift + an orange click deletes after a pop-up
  (`jim_ui_confirm`, as the browser's presets). On a list the other encoders
  turn the row's controls (blue, green, white: a module's `listed`, ABI 5),
  and white changes a setting. An orange turn icon at the top right of help
  and a bar down its right edge say it scrolls; help opens at its top.
- **The audio's load is in the bottom bar** (the owner, 2026-12-03): a small
  bar left of the battery, the share of the audio time over the last second
  (`jim_os_cpu_total`), dim; yellow from 60%; red from 80%, where the core
  refuses to add an effect (and the guard bypasses at 90% a block). No meter
  where nothing measures it (the simulator, but for its `cpu` command).
- **An empty page is an empty state** (`jim_ui_empty`; the owner, E104):
  its title large in the middle (any other hints centred below it), and a
  T key's hint above that key along the bottom ("effects list", shift + 3),
  where help's row puts it.
- **A mode key opens the mode's main page** (E104), and the mode left
  forgets where it was (the effect T3 showed, the list's row), as the stock
  firmware does.
- **A module's help is built by the host** from what it declares: its
  parameters (shift layer alongside) and its taps. A module's `help` lines
  are notes on anything else, never a description of its encoders.
- **Clicks mean the same everywhere:** an orange click enters, opens, adds
  or confirms; a blue click goes back or cancels, wherever there is
  somewhere to go back to. The top of a page stack (settings) has none: a
  key on the unit (a mode key) leaves it (the owner, 2026-12-02).
- Values show units, and the same quantity is formatted the same everywhere.
- What each key does across modules: shift as the modifier, holding help,
  the T1–T4 pages.
- Motion and refresh: what may animate, at what rate (OLED wear,
  M3.13).
- Text: sizes and where they go. The 5x7 font is temporary; a proper
  proportional font comes with the kit.

These take cues from the OP-1's workflow, as the roadmap says: familiar,
not copied. No TE graphics or assets (ADR 0005).

## Order

1. **Now (with the simulator):** `core/ui` exists, with the record, the
   theme's encoder colours, and the first widgets the shell uses (header,
   encoder bar, status, help overlay).
2. **M4:** binding, layout, the widget set the seven first modules need, the
   guidelines document, and a gallery screen in the simulator (`jimos ui-gallery`)
   with golden screenshots of every widget.
   Also the frame clock and animation (above), the custom-widget interface,
   and a fully custom-drawn showcase module.
3. **Later:** a proportional font, icons, anti-aliased lines and dials
   (E10's costs), sprites and layers, and themes.

## Exit criteria (M4)

- The first modules use kit widgets wherever one fits. The showcase module
  is fully custom-drawn and animated, and is still testable through the
  record.
- The gallery's goldens pass in the simulator.
- Each widget is documented with a screenshot generated by the simulator.
