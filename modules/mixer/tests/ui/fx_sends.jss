boot seed bundled   # TODO: among the bundled set still
# E357: the mixer's two FX sends (the owner, 2026-12-10). The master's effects list (the mixer key's shift + T3) ends
# with "fx send 1" and "fx send 2": an orange click opens the send's effect, or with none (or shift) the effects to
# choose from. Each track's blue and green on the mixer send it, post-fader, to that effect, whose sound returns into
# the mix before the master's effects. Goldens: golden/fx-sends-*.png, looked at before committing.

press tempo                       # the click off: only what the sends carry is heard
turn enc4 -100
press tempo
press tape
wait 1s                           # the tape's table is read from the storage first (E303)
down c4                           # the synth plays, recorded on track 1
wait 100ms
down rec
press play
up rec
wait 2s
press stop
up c4
wait 2s
expect audio silent

# The mixer: track 1's send 1 up full (post-fader: its level stays). Played, then stopped at once: nothing after.
press mixer
press s1
turn enc1 99
expect ui mixer.send1.1 == 99
press tape
down stop
press left
up stop
press play
wait 500ms
expect audio active
press stop
press stop                        # at once
wait 300ms
expect audio silent               # no effect on send 1 yet: nothing hears it

# The master's effects list: its sends at the bottom
press mixer
down shift
press t3
up shift
expect ui left.0 == add new effect   # the master's chain is empty: "add new" shows what can be added beside
expect ui left.1 == fx send 1
expect ui left.2 == fx send 2
turn enc4 1
expect ui list.selected == fx send 1
expect ui list.value == none
press enc4                        # none: the effects to choose from
expect ui bar.crumbs == master / fx send 1
expect ui list.selected == none
turn enc4 3                       # none, drive, eq, delay
expect ui list.selected == delay
expect ui list.rows == 12
press enc4                        # delay on send 1: its page
expect ui bar.crumbs == fx send 1 / delay
expect screen golden/fx-sends-delay.png
press t3                          # T3: back to the list, on the send's row
expect ui list.selected == fx send 1
expect ui list.value == delay
expect screen golden/fx-sends-list.png

# Heard: the delay's echoes go on after the tape has stopped
press tape
down stop
press left
up stop
press play
wait 500ms
press stop
press stop
wait 300ms
expect audio active
wait 3s

# shift + orange on the row: choose again; "none" empties it, back on the row
press mixer
down shift
press t3
up shift
turn enc4 1
down shift
press enc4
up shift
expect ui bar.crumbs == master / fx send 1
turn enc4 -5
press enc4
expect ui list.selected == fx send 1
expect ui list.value == none
