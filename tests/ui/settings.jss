# The settings page (the owner, 2026-12-01): shift + help opens it; a list, blue (enc1) scrolls, orange (enc4) edits; a blue click goes back, an orange click is the next page (none yet).

down shift
press help
up shift
expect ui bar.mode == settings
expect ui bar.back == blue           # a blue click goes back: the blue arrow
expect ui list.rows == 3
expect ui list.selected == screen timeout
expect ui list.value == 30 s
expect visible
expect screen golden/settings.png
down help                       # help: the row's controls, blue then orange
expect ui help == settings / screen timeout
expect ui hint.0 == blue turn: scroll list
expect ui hint.1 == blue click: back
expect ui hint.2 == orange turn: change it
up help
turn enc4 -1                    # 30 s -> 10 s
expect ui list.value == 10 s
turn enc1 1
expect ui list.selected == force simple synth view
expect ui list.value == off
turn enc1 5                     # clamps at the last row
expect ui list.selected == safe area finder
expect ui list.value == >             # it opens something: the orange arrow
turn enc1 -1
press enc4                      # orange click on a setting: the next page; none yet, still here
expect ui list.rows == 3
press enc1                      # blue click: back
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
turn enc1 1
turn enc4 1                     # force simple synth view: on
press enc1
expect no ui probe
expect ui label.enc1 == level    # the standard screen instead

module unnamed                   # a parameter without a name: refused (names are required, 2026-12-01)
expect log module: refused: each encoder's parameter needs a name
expect no ui label.enc1          # no module in the synth slot
