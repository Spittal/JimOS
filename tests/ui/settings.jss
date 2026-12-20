# The settings page (the owner, 2026-12-01): shift + help opens it; a list, orange (enc4) scrolls as every list, white (enc3) edits (the owner, 2026-12-02); a mode key leaves it (the owner, 2026-12-02: no blue back at the top), an orange click is the next page (none yet).

boot seed tests                             # the core's test modules (tests/modules)
down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
down shift
press help
up shift
expect ui bar.mode == settings
expect no ui bar.back                # the top: nothing to go back to (a mode key leaves)
expect ui list.rows == 6                # its own five, then the loaded modules with settings (the reel)
expect ui list.selected == screen timeout
expect ui list.value == 10 min          # the default (the owner, 2026-12-02)
expect visible
expect screen golden/settings.png
down help                       # help: the row's controls, blue then orange
expect ui help == settings / screen timeout
expect ui hint.0 == white turn: change it
expect ui hint.1 == orange turn: scroll list
expect no ui hint.2                # the keys that leave aren't listed (the owner, 2026-12-20)
up help
turn enc3 -5                    # 10 min -> 10 s
expect ui list.value == 10 s
turn enc4 1
expect ui list.selected == force simple synth view
expect ui list.value == off
turn enc4 1                     # issue #124: what a computer hears over USB audio: the master, or a module that sends
expect ui list.selected == usb out
expect ui list.value == master
turn enc3 1                     # the input's module, the one placed that declares "usb-out"
expect ui list.value == feed
expect log usb out: feed
turn enc3 1                     # the last of the list: it stays
expect ui list.value == feed
turn enc3 -1
expect ui list.value == master
expect log usb out: master
turn enc4 2
expect ui list.selected == utilities   # the utilities (ABI 7 amendment, the owner, 2026-12-07)
expect ui list.value == >             # it opens something: the orange arrow
turn enc4 1                     # a module's row: its settings in a column beside the rows (the owner, 2026-12-04)
expect ui left.selected == reel
expect ui columns.active == left
expect ui right.0 == speed: slow
expect ui right.1 == at the end: stops
expect screen golden/settings-module.png
press enc4                      # an orange click: into its settings
expect ui columns.active == right
turn enc3 1                     # white changes the one highlighted
expect ui right.0 == speed: fast
turn enc4 1
turn enc3 1
expect ui right.1 == at the end: loops
expect no ui right.press             # a setting a turn changes: no white click shown
turn enc4 1                     # an action (issue #127): white's click shown on its row while it is selected
expect ui right.press == clean heads: ready
expect screen golden/settings-action.png
turn enc3 1                     # a turn is no action
expect ui right.2 == clean heads: ready
press enc3                      # white pressed: done
expect ui right.2 == clean heads: cleaned
turn enc4 -1
expect no ui right.press
press enc1                      # a blue click: back to the rows
expect ui columns.active == left
press tape
expect ui reel.end == loops          # the module has it
down shift
press help
up shift
turn enc4 -3                    # back past storage, which opens a page too (settings reopens on the row left)
press enc4                      # orange click on a setting: the next page; none yet, still here
expect ui list.rows == 6
press enc1                      # blue click: nothing, at the top
expect ui list.rows == 6
press synth                     # a mode key leaves
expect no ui list.rows
expect ui bar.mode == synth
expect no ui bar.back

wait 9s                          # the timeout is 10 s now
expect no ui screensaver
wait 2s
expect ui screensaver == JimOS
press drum

module probe                     # a synth that draws its own screen
down synth                       # the OS starts again, on tape: to the synth page
up synth
expect ui probe == custom
down shift
press help
up shift
turn enc4 1
turn enc3 1                     # force simple synth view: on
press synth
expect no ui probe
expect ui label.enc1 == level    # the standard screen instead

module unnamed                   # a parameter without a name is unused (ADR 0020, section 4; E324): no block,
press synth                      # no help line, and its encoder does nothing
expect ui label.enc1 == level
expect no ui label.enc2
expect ui label.enc3 == three
turn enc2 5
expect no ui label.enc2
down help                        # help: a line for each control it names, none for green
expect ui hint.0 == blue turn: level
expect ui hint.1 == white turn: three
expect ui hint.2 == orange turn: four
up help

# Every top-level key leaves settings for its page, as from anywhere (the owner, 2026-12-20): tempo, the four modes,
# the sequencer, the input (mic) and the album (com); even from a module's settings, and never as that page's own key
press mixer
down shift
press help
up shift
turn enc4 10                     # a module's row, into its settings
press enc4
expect ui columns.active == right
press mixer                      # the mixer key, in mixer mode: the page, not the master's flip (M1 to M2)
expect no ui columns.active
expect ui bar.mode == master
expect no log master M2
down shift
press help
up shift
press tempo
expect no ui list.rows
expect ui bar.mode == tempo
down shift
press help
up shift
press usb
expect ui bar.mode == album
down shift
press help
up shift
press seq
expect ui bar.mode == sequencer
down shift
press help
up shift
press mic
expect ui bar.mode == input
