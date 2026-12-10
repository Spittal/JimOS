# The clocks list (E336; the owner, 2026-12-10: "a shift + tempo list chooses the clock module, like every other
# place"): shift + the tempo key, from any mode, lists the clock modules after "none", the one in use marked; an
# orange click uses the row's and opens its page, a blue click goes back. A second clock (modules/beat, the scaffold's
# from `jimos module new --kind clock`) chosen there takes over the tempo page and the click; the tempo is the core's,
# so the first sees what the second set. "none" empties the place, and the tempo key's page says how to choose one.
# Run: jimos test. Goldens: golden/clocks-list.png, golden/clocks-none.png, looked at.

store put build:jmod/org.jimos.beat.jmod modules/org.jimos.beat.jmod
wait 1500ms
expect log module: loaded org.jimos.beat (disk)

press tempo
expect ui bar.crumbs == tempo / tempo
expect ui metronome.tempo == 120.0
down help
expect ui hint.5 == tempo: tap | shift: clocks   # the tempo key, as its own mark
up help

down shift                                       # shift + tempo: the clocks
press tempo
up shift
expect ui bar.crumbs == multitrack / clocks      # the mode's, as every list
expect ui list.rows == 3
expect ui row.0 == none
expect ui list.selected == tempo
expect ui list.value == in use
expect screen golden/clocks-list.png
down help
expect ui hint.3 == tempo: its page | shift: this list
up help

turn enc4 1                                      # beat: used, its page
expect ui list.selected == beat
press enc4
expect log hello from beat
expect ui bar.crumbs == tempo / beat
expect ui block.enc1 == 120.0
turn enc1 5                                      # it asks the core for the tempo
expect ui block.enc1 == 125.0

down shift                                       # back to the first: it shows the tempo the second set
press tempo
up shift
expect ui list.selected == beat
turn enc4 -1
press enc4
expect ui bar.crumbs == tempo / tempo
expect ui metronome.tempo == 125.0

down shift                                       # none: the place empty, and the page says how to choose one
press tempo
up shift
turn enc4 -1
expect ui list.selected == none
press enc4
expect ui bar.crumbs == tempo / none
expect screen golden/clocks-none.png

press synth                                      # from another mode too
down shift
press tempo
up shift
expect ui bar.crumbs == synth / clocks
expect ui list.selected == none
expect ui list.value == in use
