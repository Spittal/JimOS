# The settings page (the owner, 2026-12-01): shift + help opens it; a list, orange (enc4) scrolls as every list, white (enc3) edits (the owner, 2026-12-02); a mode key leaves it (the owner, 2026-12-02: no blue back at the top), an orange click is the next page (none yet).

down shift
press help
up shift
expect ui bar.mode == settings
expect no ui bar.back                # the top: nothing to go back to (a mode key leaves)
expect ui list.rows == 4
expect ui list.selected == screen timeout
expect ui list.value == 10 min          # the default (the owner, 2026-12-02)
expect visible
expect screen golden/settings.png
down help                       # help: the row's controls, blue then orange
expect ui help == settings / screen timeout
expect ui hint.0 == white turn: change it
expect ui hint.1 == orange turn: scroll list
expect ui hint.2 == a mode key leaves settings
up help
turn enc3 -5                    # 10 min -> 10 s
expect ui list.value == 10 s
turn enc4 1
expect ui list.selected == force simple synth view
expect ui list.value == off
turn enc4 5                     # clamps at the last row
expect ui list.selected == safe area finder
expect ui list.value == >             # it opens something: the orange arrow
turn enc4 -2                    # past storage, which opens a page too
press enc4                      # orange click on a setting: the next page; none yet, still here
expect ui list.rows == 4
press enc1                      # blue click: nothing, at the top
expect ui list.rows == 4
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
expect ui probe == custom
down shift
press help
up shift
turn enc4 1
turn enc3 1                     # force simple synth view: on
press synth
expect no ui probe
expect ui label.enc1 == level    # the standard screen instead

module unnamed                   # a parameter without a name: refused (names are required, 2026-12-01)
expect log module: refused: each encoder's parameter needs a name
expect no ui label.enc1          # no module in the synth slot
