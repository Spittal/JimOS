# E357: the mixer's two FX sends (the owner, 2026-12-10). The master's effects list (the mixer key's shift + T3) ends
# with "fx send 1" and "fx send 2": an orange click opens the send's effect, or with none (or shift) the effects to
# choose from. Each track's blue and green on the mixer send it, post-fader, to that effect, whose sound returns into
# the mix before the master's effects.
# The set is built here: the mixer alone, then the test tape whose track 1 hums while it runs (test.reel.hum: a
# square at -18 dBFS, 4096 of 32767), and the test effect (gain: it passes what it is sent, so a send's return is
# heard as the track louder). Run: jimos module test mixer. Golden: golden/fx-sends-list.png.
boot seed none
module load build:jmod/test/test.reel.hum.jmod
module load build:jmod/test/test.gain.jmod
wait 100ms
# The mixer: track 1's send 1 up full (post-fader: its level stays). No effect on send 1 yet: nothing hears it.
press mixer
expect ui bar.crumbs == master / mixer
press s1
turn enc1 99
expect ui mixer.send1.1 == 99
press play
wait 500ms
expect audio peak > 3500          # the track alone
expect audio peak < 4500
press stop
press stop
wait 300ms
expect audio silent
# The master's effects list: its sends at the bottom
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
expect ui list.rows == 2          # none, and the one effect installed
turn enc4 1
expect ui list.selected == gain
press enc4                        # gain on send 1: its page
expect ui bar.crumbs == fx send 1 / gain
press t3                          # T3: back to the list, on the send's row
expect ui list.selected == fx send 1
expect ui list.value == gain
expect screen golden/fx-sends-list.png
# Heard: what track 1 sends comes back from the effect, into the mix
press play
wait 500ms
expect audio peak > 5000          # the track and its send's return
press stop
press stop
wait 300ms
# Green is send 2: nothing on it, nothing more heard; blue back to 0: the track alone again
press t1
turn enc2 99
expect ui mixer.send2.1 == 99
turn enc1 -99
expect ui mixer.send1.1 == 0
press play
wait 500ms
expect audio peak < 4500
press stop
press stop
# shift + orange on the row: choose again; "none" empties it, back on the row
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
