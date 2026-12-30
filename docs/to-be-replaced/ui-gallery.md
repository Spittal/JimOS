# The widget gallery

Every widget of the UI kit (`jim/ui.h`), as the simulator draws it. Each picture is a golden screen of the session
[tests/ui/gallery.jss](https://github.com/Spittal/JimOS/blob/main/tests/ui/gallery.jss), drawn by the core's test utility
[tests/modules/gallery.c](https://github.com/Spittal/JimOS/blob/main/tests/modules/gallery.c): a page for each widget, orange turning the pages. When a widget
changes on purpose, `./jimos test --update-goldens gallery` makes these pictures again, and this page shows the new
look.

[The UI guidelines](https://jimos.biz/docs/ui-guidelines/) say when to use each widget. [Drawing a screen](https://jimos.biz/docs/drawing/) covers your own
pictures. Each section names its call. **Module** marks a call in the export table that a module may make, and
**core** marks one only the core's own pages use. A module's page gets the core-only ones without calling them: help,
for example, is built from what it declares.

## Text

![The font at scales 1, 2 and 3](../../tests/ui/golden/gallery-text.png)

`jim_text`, `jim_text_width` (module). The font: capitals only (E363), 7 pixels high and proportional, 1 to 5 wide with
a pixel between (E463), at scale 1 for labels and crumbs, 2 for values, 3 for a pop-up. Measure with
`jim_text_width`, never by counting characters. Every character it has is on the first two lines.

## Blocks

![A page of blocks: every gauge](../../tests/ui/golden/gallery-blocks.png)

`jim_ui_blocks` (module). The default page: one block an encoder, blue to orange, the shift layer dim below. The
gauges, left to right: a bar (`JIM_UI_GAUGE_BAR`), a bar from the middle (`CENTRE`), a slider (`SLIDER`) and dots
(`DOTS`); below them a picked dot (`PICK`), a staircase (`STAIRS`), a line of text (`TEXT`), and an empty block, an
encoder that does nothing here. The core builds this page from a module's parameters; a module's `show` says a value
in words.

## A picture above the blocks

![A picture on top, the blocks below](../../tests/ui/golden/gallery-picture.png)

`jim_ui_blocks` with `visual` set (module). It returns the rectangle for the picture: a module's `visual()` draws
there, here in paths (`jim/path.h`) in the encoders' colours. Holding shift puts the shift layer's blocks in the bottom
row.

## List

![A list](../../tests/ui/golden/gallery-list.png)

`jim_ui_list`, `jim_ui_list_marked` (module). Orange scrolls it, and the selected row has the orange marker. A row
with no value opens something (the orange arrow). Small bars show what green, white and orange turn on that row. A
row a click acts on shows that click's icon in its encoder's colour (`JIM_UI_MARK_CLICK`, white here).

## Two columns

![Two lists side by side](../../tests/ui/golden/gallery-columns.png)

`jim_ui_columns` (core): the sound browser, and the effects and modulators lists on "add new". Orange scrolls the
active column. The marks: what is loaded now (the yellow dot), the user's own (the hollow square), a row a click acts
on, and loading (a spinner).

## Modal list

![A list in a modal box, read upwards](../../tests/ui/golden/gallery-modal.png)

`jim_ui_modal`, `jim_ui_modal_list` (core): the history. Anchored to the bottom, so the newest row is at the bottom
and the list is read upwards.

## Pages and arrows

![Where a page of several is, and the arrows](../../tests/ui/golden/gallery-pages.png)

`jim_ui_pages`, `jim_ui_arrow` (module). A short bar for each page, the shown one white. The arrows say a blue click
goes back and an orange click goes on. The page's name shows for a second after the page changes, then fades.

## Scope

![A scrolling waveform](../../tests/ui/golden/gallery-scope.png)

`jim_ui_scope` (module). A ring of each column's lowest and highest sample, oldest first, in the gain encoder's colour
(the inputs' pages; `jim/dsp/scope.h` fills the ring).

## Colours and meters

![The encoders' colours, the tracks' colours, meter lengths](../../tests/ui/golden/gallery-colours.png)

`jim_ui_encoder_colour`, `jim_ui_track_colour`, `jim_ui_meter_db` (module). The four encoders' colours, which mean
position and nothing else. Below them the eight tracks' colours, then a meter's length at 0, -6, -18 and -42 dB.

## Icons

![The encoders' icons, turned and clicked, and shift](../../tests/ui/golden/gallery-icons.png)

`jim_ui_icon`, `jim_ui_icon_shift` (module). A turn is a disc with arrows going round it. A click is the disc with rays
bursting off it. Both move while shown, so a page with an icon draws frames.

## Keys

![Every key's icon](../../tests/ui/golden/gallery-keys.png)

`jim_ui_key_icon` (module). Every key's cap with its mark, in `jim_ui_key`'s order: the T keys, the number keys' tape
marks, the tape's keys, the transport, the mode keys, help, then the input's sources, the COM key, the bounce and the
metronome.

## Marks

![Keys' marks alone, at three sizes](../../tests/ui/golden/gallery-marks.png)

`jim_ui_mark`, `jim_ui_mark_sized` (module). A key's mark without its cap, as a status icon (the tape's transport lit
or dim), at one, two and three times its size or stretched to any size.

## Help

![Help: a line a control, then the keys](../../tests/ui/golden/gallery-help.png)

`jim_ui_hints` (core). A module's help is built by the host from what it declares. A line a control, blue to orange,
each turn before its click, the shift variant on the same line. The T keys sit along the bottom. Orange scrolls it
when it doesn't fit, and the orange icon at the top right says so.

## Empty state

![An empty page](../../tests/ui/golden/gallery-empty.png)

`jim_ui_empty` (module). The title large in the middle, what to do below it, and a T key's hint above that key.

## Confirm and ask

![Asking before a delete](../../tests/ui/golden/gallery-confirm.png)

![Asking before another action](../../tests/ui/golden/gallery-ask.png)

`jim_ui_confirm` (module), `jim_ui_ask` (core). A blue click keeps the thing, an orange click does it, and any other
key keeps it.

## Pop-up

![A value shown big](../../tests/ui/golden/gallery-pop-up.png)

![Marks shown big, one chosen](../../tests/ui/golden/gallery-pop-up-marks.png)

`jim_ui_big` (module). For about a second over any page (`JIM_UI_POPUP_MS`): a value large (the octave), or a row of
marks with the chosen one framed (the input's sources).

## Text entry

![Naming a preset](../../tests/ui/golden/gallery-text-entry.png)

`jim_ui_text_begin`, `jim_ui_text_input`, `jim_ui_text_draw`, `jim_ui_text_hints` (core). Blue turns letters, green
turns digits and signs, left and right move the cursor, an orange click finishes, a blue click cancels.

## The logo

![The JimOS logo](../../tests/ui/golden/gallery-logo.png)

`jim_ui_logo` (core): the start screen and the screensaver.

## The bottom bar

`jim_ui_bar` (module), along the bottom of every picture above. It shows a blue arrow when a blue click goes back,
the breadcrumbs, a status, the audio's load and the battery. A page of blocks gets it from the core. A page with its
own `draw()` draws it.
