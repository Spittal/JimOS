# UI guidelines: how a JimOS screen behaves

Every JimOS screen speaks one language, whether the core draws it or a module does. This page collects that language
in one place. Until now it lived in the UI kit's plan ([issue #30](https://github.com/Spittal/JimOS/issues/30)),
the comments in `jim/ui.h` and the commit log. [docs/drawing.md](https://jimos.biz/docs/drawing/) covers what pictures look like and what
makes them fast. [The widget gallery](https://jimos.biz/docs/ui-gallery/) shows each widget. This page covers how a screen
*behaves*: what the colours, clicks, keys and words mean.

The conventions take their cues from the OP-1's own workflow (the owner, 2026-12-03: read the OP-1 guide first).
They are familiar, not copied, and use no TE graphics or assets. Where JimOS goes its own way, the owner chose it,
and the choice is dated below.

Follow them and a module gets them for free. Most come from the UI kit (`jim/ui.h`): a page built from blocks,
lists, help and pop-ups behaves this way without any extra code.

## Encoder colours mean position

- **The four encoders are blue, green, white and orange**, left to right, and nothing else. The fourth is never
  called red, in code, docs or on screen (the owner, 2026-12-02). `jim_ui_encoder_colour` gives each one.
- **A colour on screen means an encoder.** Whatever an encoder changes is drawn in that encoder's colour: its block,
  its part of the picture, its bar on a list row, its icon in help. A colour that means something else (a track's
  colour, a character's) is never one of the four.
- **Each place uses the encoders in the same order**, blue first. A page with fewer than four controls leaves the
  rest empty. An encoder that does nothing on a page gets an empty, faint block. Its colour still marks where it is.
- **Track colours** (`jim_ui_track_colour`) belong to the multitrack's lanes and the mixer's strips, one per track
  (the owner, 2026-12-04).

## Clicks mean the same everywhere

- **An orange click enters, opens, adds or confirms.**
- **A blue click goes back or cancels**, wherever there is somewhere to go back to. The top of a page stack (settings)
  has nowhere to go back to: a key on the unit leaves it (a mode key; the owner, 2026-12-02).
- **Green and white clicks are a list row's own actions** (a preset's rename and overwrite, E460). A row that one acts
  on shows help's click icon, in that encoder's colour, at its right end while it is selected
  (`JIM_UI_MARK_CLICK`, the owner, 2026-12-20: every list's actions say so).
- **Shift + an orange click deletes**, after a pop-up that asks (`jim_ui_confirm`). In that pop-up, a blue click keeps
  the thing and any other key keeps it too. Other actions that can't be undone ask the same way (`jim_ui_ask`:
  "overwrite NAME?").

## Orange scrolls every list

Orange is where the hand rests while playing (the owner, 2026-12-02). So orange scrolls every list: settings, the
effects and modulators lists, help that doesn't fit, the sound browser's columns, and the history. Blue and green
never scroll a list (the owner, 2026-12-03).

- **The selected row has the orange marker**, and its value is drawn in orange, because orange edits it.
- **A row that opens something** shows a small orange arrow pointing right where its value would be. An orange click
  opens it.
- **The other encoders turn the selected row's controls** (blue, green, white: a module's `listed`). Each control is
  drawn as a small bar in its encoder's colour on the row.
- **Shift + orange moves** an effect within its list.
- **A list that scrolls says so**: an orange turn icon at the top right and a bar down the right edge. Help opens at
  its top.

## Pages and the keys

- **A mode key opens its mode's main page** (E104). Leaving a mode forgets where it was, such as which effect T3
  showed or the list's row, as the OP-1 does.
- **T1 to T4 are the page's four views.** Effects (T3) and modulators (T4) work as stacks, and work alike (the owner,
  2026-12-03). Each key shows the effect or modulator shown last. With none, it shows an empty state that prompts
  shift + 3 or shift + 4. Shift + the key opens the list. On the list's "add new" row the list splits into two
  columns, what can be added beside it (`jim_ui_columns`): an orange click enters, orange scrolls, an orange click
  adds, a blue click goes back.
- **Shift is the modifier**, on every page: a block's shift layer, a key's second action, the deletes.
- **Holding help shows help** (below); shift + help opens settings.
- **Several pages of one thing** show where you are with `jim_ui_pages` (the owner, 2026-12-14): a short bar for each
  page, the current one white, a blue arrow when a blue click goes back, an orange arrow when an orange click goes on.
  The page's name shows for a second, then fades.

## A page is blocks, and the picture above them

The default look is the UI kit's blocks (the owner, 2026-12-07; [docs/drawing.md](https://jimos.biz/docs/drawing/), "Style"). One block
is one encoder's control: a strip of the encoder's colour, the label small and dim, the value large in the encoder's
colour, and a gauge along the bottom that suits the value. A page is two rows:

- **With a picture** (a module's `visual`), the picture is the top row and the encoders' blocks the bottom one.
  Holding shift puts the shift layer's blocks in their place.
- **Without a picture**, the encoders' blocks sit on top and the shift layer's below them, dim. Holding shift swaps
  them: the shift row lit, the top one dim.

Pick the gauge that suits the value: a bar for an amount, a bar from the middle for a depth or a bend, a slider for a
tempo, dots for a count, a picked dot for a choice, a staircase for a level, a line of text for a name.

A module that owns its whole screen with `draw()` (full art: Gears, Bricks, the tape) still takes its words and values
from the kit.

## Help shows controls as icons

Help is built by the host from what a module declares: its parameters (with the shift layer beside them), its taps,
and its `key_help`. A module's own `help` lines are notes on anything else, never a description of its encoders
(the owner, 2026-12-02; E100, E104).

- **Each line is a control's icon, then a word or two.** A turn is a disc in the encoder's colour with arrows going
  round it. A click is the disc with rays bursting off it. Shift is an up arrow. A key is its key cap with its mark.
- **The lines run left to right, in encoder order**: blue, green, white, orange, each encoder's turn before its click.
  A control's shift variant sits on the same line, after shift's arrow.
- **Then the keys**, each as its icon. The T keys sit in a row along the bottom, above where the keys are, as numbers
  ("1: sound", shift's below). Never "T3".
- **Notes come last**, as text, with a gap above them.
- **The title is small and says where you are**: "synth / gears", "effects / drive", "settings / screen timeout".
- **Help doesn't mention what is obvious** from the OP-1's conventions (E462: a held number key saving a preset).

## Every icon moves

Every icon moves, everywhere (E104): a turn's arrows go round, a click's rays burst. While any icon is on screen the
shell draws frames. A page with no icons draws none and costs nothing.

## Pop-ups, empty pages and text entry

- **One pop-up for every moment** (`jim_ui_big`, the owner, 2026-12-03 and 2026-12-04): the octave as the arrows
  move it, the tape's zoom, the input's sources, a held number key's count. It shows the label small, then the value
  large in a framed black box in the middle, for about a second (`JIM_UI_POPUP_MS`), over whatever is there.
- **An empty page is an empty state** (`jim_ui_empty`): its title large in the middle, and what to do centred below
  it. A T key's hint sits above that key along the bottom, where help's row puts it ("effects list", shift + 3).
- **A modal** (`jim_ui_modal`, help's look) is for a list read over the page: the history, read upwards from the
  newest at the bottom (issue #127).
- **Text entry** (`jim_ui_text`, E355) is the same everywhere names are typed. Blue turns letters, green turns digits
  and signs, left and right move the cursor, an orange click finishes, a blue click cancels. Names are in capitals
  only (E363, the owner, 2026-12-11).

## The bottom bar

There is no top bar (the owner, 2026-12-01). A small, dim bar runs along the bottom of the safe area, with a 10-pixel
gap kept clear above it:

- **Breadcrumbs** on the left ("synth / gears"), after a small blue arrow pointing left when a blue click goes back.
- **A status** before the battery, brighter, when something is worth saying ("mic in", "saved NAME").
- **The audio's load**, as a small bar: dim, yellow from 60 %, red from 80 %. At 80 % the core refuses to add an
  effect (the owner, 2026-12-03). The bar isn't drawn where nothing measures the load.
- **The battery's percent**, with a lightning bolt while plugged in (the owner, 2026-12-29): still when it isn't charging,
  filling from its foot again and again while it is.

The bezel's lip hides the screen's bottom edge from most angles, so only what isn't critical goes in the bar.

## The safe area

The panel drives pixels that its bezel hides: the right column and about the bottom 15 rows (E35, E39). The kit lays
every widget out inside `jim_ui_safe()`. A picture may run to the edges. Nothing the user must read goes outside the
safe area. In the simulator, `expect visible` fails a screen that puts a widget under the bezel.

## Values and units

- **A value shows its unit**: "0.9 hz", "4.8 ms", "-6 db", "+2 st", "65 %", "1/4". A module says how through `show`.
  Without it, a choice shows its name and a value shows 0 to 100.
- **The same quantity is written the same way everywhere.** Write units as hz, ms, s, db, st and %. The font draws
  only capitals, so the case in the source doesn't show, but keep it the same anyway.
- **Show the state, not the request.** A page reads the core's state and asks for changes. When a change takes a
  moment, the page shows what the state says, not what was asked for (principle 6).

## Text

- **Words are short.** A label is a word, a hint a word or two, a value its number and unit.
- **Sizes have places**: labels and crumbs small (scale 1), values large (scale 2, or 1 when they don't fit), a
  pop-up's value or an empty state's title larger.
- **One font.** Capitals, 7 pixels high, each glyph as wide as it needs (an I is 1, an M 5) with a pixel between.
  Modules don't bring their own: the screens read as one. Measure text with `jim_text_width`.
- **Words come from the kit.** Even a full-art screen writes its words and values with the kit's text, so the record
  (`jimos ui`) and help can read them.

## Motion

From [docs/drawing.md](https://jimos.biz/docs/drawing/), which has the reasons and the measurements:

- **Turning a control changes only its part.** Nothing else dims, and nothing pops up to say what the picture already
  shows.
- **Continuous changes fade, they don't pop.** When a parameter adds or removes something, its opacity follows the
  value.
- **Motion follows the sound, not the keys**: smoothed over about 0.2 s, exponential along decibels and octaves. It
  stops when the sound stops.
- **Time, never frames.** The frame rate is 42, 21 or 14 a second and changes with the load. Animate by
  `jim_ui_time()` or the audio's frames. `jim/anim.h`'s easing curves, tween and spring all take time.
- **Ease what arrives and what leaves.** Something arriving eases out (fast, then settling: `JIM_EASE_OUT`), something
  leaving eases in, and something moving from one place to another eases at both ends. A value that follows a moving
  target (a needle, a part following a parameter) is a spring, which never overshoots.
- **A still screen asks for nothing.** A page draws frames only while it moves (`animating`, an icon on screen).
- **Nothing strobes.** Repeating features stay under about 21 a second.

## The record

Every kit widget records what it drew: its name, its value as shown and its bounds. That record is what `jimos ui`
and a session's `expect ui` read. Something a module draws itself, it records with `jim_ui_note`, so its screen stays
testable and help keeps working.
