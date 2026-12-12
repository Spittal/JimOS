# ADR 0015: Utility modules

**Status:** accepted 2026-12-07 (the owner: "make utility module part of the ABI and include safe area finder and
stack as two modules. Utility modules live in the settings page as their own item"). An ABI 7 amendment
(`jim/module.h`).

## Context

The owner asked for a page showing what JimOS is and what is installed on it: the stack, designed with the mockup
`tools/mockups/stack.html` (removed 2026-12-09, the owner; in git history before 7da9093). It is not a sound, so it fits no kind of module. The safe-area finder (E42) was already
such a page, built into the core (`core/os/src/safe_finder.c`) and opened from a settings row. The owner: both are
utilities, and utilities are modules.

## Decision

1. **A kind, `JIM_MODULE_UTILITY`** (10): a page about the unit itself, with no audio. `process()` is never called
   and may be null; `init`, `handle_event` and `draw` are required. Parameter names are optional (help shows the
   ones it names). Every callback runs in the main loop.
2. **In settings, as one item.** Settings' "utilities" row opens a list of the installed utilities (orange scrolls,
   an orange click opens one, a blue click goes back). An open utility gets every encoder: turns as
   `JIM_EVENT_TURN` (`param` the encoder, 4-7 with shift; the host keeps no values), clicks but blue's as
   `JIM_EVENT_TAP` when the tap is named. A blue click goes back to the list; a mode key leaves settings, as from any
   settings page. `JIM_EVENT_SHOWN` 1 when it opens and 0 when it closes.
3. **Its state is fresh each time it opens** (zeroed, then `init`), in main-loop memory the core keeps for the one
   utility open (4 KB at most; SDRAM on the unit). Its motion goes by `jim_ui_time()`, the frame's time; `idle()`
   and `animating()` work as for any module's own screen.
4. **The host draws the bottom bar over its page** ("utilities / stack", with blue's back arrow), unless it sets
   `JIM_FLAG_WHOLE_SCREEN` and draws every row itself (the finder: the bar may be what the bezel hides).
5. **What is installed, read-only:** `config.installed` and `installed_count`, every module the platform gave the
   core (the instruments, the catalogue, the modules in the fixed places, the utilities), each once. Given to
   utilities only.
6. **The screen's safe area is asked for, not written** (docs/architecture.md, principle 6):
   `JIM_ACTION_SET_SAFE_AREA` with `JIM_SAFE_AREA_ACTION(left, top, right, bottom)`, the pixels hidden on each side.
   The reducer records it as it does a `TAKE_SAMPLE`; the main loop applies it (`jim_ui_set_safe`), logs E42's line
   (`safe: left 0 top 0 right 316 bottom 146 rect 0,0,317,147`) and refuses one leaving less than half the screen.
   It lasts until the next start, as before. Pages read it with `jim_ui_safe()` and the screen with `jim_ui_screen()`.

**Amended 2026-12-09 (ADR 0020, E258 and E259):** 5 and 6 are services now. What is installed is the system service's
(`config->system->installed`, the capability `system`). The safe area is asked for with the screen-set service
(`jim_screen_set_safe_area(config->screen_set, ...)`, the capability `screen-set`, which the owner grants), and read
from the screen service (`config->screen->state`). The action and the reducer's part are the core's own.

**Amended 2026-12-12 (the owner: "utilities should not be second class"; docs/plans/modules-equal.md, phase 0):** a
utility's page goes through the page code every module's page does (`core/os/src/os.c`, the page target). 2's
"every turn as `JIM_EVENT_TURN`, the host keeps no values" is gone: as for any module, a parameter it names has a
value the host keeps, shown in its block and sent as `JIM_EVENT_PARAM`; one it also marks `endless` gets the detents
as `JIM_EVENT_TURN`; an encoder it doesn't name does nothing. Its blocks are recorded (`expect ui`), its help is
built from its parameters, taps and `key_help` (blue's click reads "back"), and it gets the keys it asks for. What
still differs follows from 3, its having no place in the graph: the fresh state while the page is open, callbacks in
the main loop, blue's click back, `JIM_EVENT_SHOWN` at open and close, and the whole screen for one with a `draw()`.

## The two utilities

- **safe area** (`modules/safearea`): the finder, moved out of the core unchanged in what it shows. It now applies
  the safe area as the lines move (the core logs each change, as the finder did), not only when closed: its page
  covers the whole screen, so nothing laid out in the safe area shows while it is open.
- **stack** (`modules/stack`): the owner's design. It opens on the project's principles (audio and visual
  performance; user & developer experience; built for the community); blue's first detent scrolls them away to the
  JimOS foundation, a gridded plate in perspective, and each detent after drops the next installed module onto it
  as a tower of blocks, the kinds in clusters in the owner's order, the field turning with blue. Past the last tower
  blue only spins the field; turned back from there, the first detent takes the last tower off. A tower's height is
  the memory its module asks for (`state_size`, a block a doubling from 64 bytes): the mockup used code size, which
  the unit doesn't know at run time. On the right, what the field holds, scrolling with it.

## Consequences

- Settings' "safe area finder" row became "utilities"; the finder is one more step away (the owner's choice: one item).
- The stack's kinds have colours of their own beyond the encoders' four (the owner chose them with the mockup), an
  exception to docs/drawing.md's "colour means encoder" for this page.
- A utility doesn't sound, so it never costs audio time; its drawing follows docs/drawing.md's budget.
- **The stack's cost, and its look, at 42 frames a second** (the owner, 2026-12-07: "simplify it to get full 42
  frames a second"). `bench/bench_stack_screen.c`, simulator cycles a frame, the list written and played into 8 strips,
  every tower up: Gears' screen is 2.55 M, about 15.6 ms of drawing on the unit, and runs at 42. The first cut was 5.38
  M (about 21 a second). Steps, each measured:
  - the sides' black fills as one silhouette a tower, each edge stroked once: 4.30 M (the same picture);
  - the plate's fills dropped (black on black and a 6 % tint), only the newest tower's top tinted, single seam lines,
    the grid dim and opaque rather than blended: 3.32 M;
  - the towers glass: their silhouettes not filled, so towers behind show through, as the PS2's clear towers do
    (0.92 M); every top an opaque tint again (+0.16 M): 2.57 M;
  - the field drawn about 10 % smaller: **2.46 M every tower still, 2.43 M one falling**.
  The seams (a line between each two blocks) are 0.5 M of it; the list on the right 0.3 M. It draws only while
  something moves (a fall, a turn: under a second each); at rest `animating()` is 0 and no frame is drawn.
- **On the unit** (SOUND30's dry run, the Platform lane, 2026-12-07; blue turning for 10 s): 422 frames, 42 a second;
  drawing 6.6 ms a frame (the list 2.1, played 4.5), the frame's wall time 10.4 ms mean, 12.1 ms at most, none late,
  audio never late. The stack's least free fell to 324 bytes with the stack open, under the 400 to keep (docs/drawing.md,
  speed 8): `box()` kept its corners and hull on the stack, 344 bytes of frame (`-fstack-usage`). They are static now,
  its frame 48 bytes. Confirmed on the unit (b8428f3 from RAM): 584 bytes least free before and after opening it, 556
  after 10 s of turning blue; still 42 a second (423 frames in 10 s, drawing 7.9 ms mean, none late).
