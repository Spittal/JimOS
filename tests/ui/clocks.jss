# The clocks list (E336; the owner, 2026-12-10: "a shift + tempo list chooses the clock module, like every other
# place"): shift + the tempo key, from any mode, lists the clock modules after "none", the one in use marked; an
# orange click uses the row's and opens its page, a blue click goes back. "none" empties the place, and the tempo
# key's page says how to choose one; chosen again, the clock is back with the tempo as it was. (A second clock is
# `jimos module new NAME --kind clock`; none is in the tree.)
# Run: jimos test.

boot seed tests                             # the core's test modules (tests/modules)
press tempo
expect ui bar.crumbs == tempo / tick
expect ui encoder.enc1 == 120.0
turn enc1 5
expect ui encoder.enc1 == 125.0
down help
expect ui hint.3 == shift+tempo: clocks          # the tempo key's list, said by the core (after the clock's three)
up help

down shift                                       # shift + tempo: the clocks
press tempo
up shift
expect ui bar.crumbs == multitrack / clocks      # the mode's, as every list
expect ui list.rows == 2
expect ui row.0 == none
expect ui list.selected == tick
expect ui list.value == in use
down help
expect ui hint.3 == tempo: its page | shift: this list
up help

turn enc4 -1                                     # none: the place empty, and the page says how to choose one
turn enc4 -1
expect ui list.selected == none
press enc4
expect ui bar.crumbs == tempo / none
expect ui empty == no clock
expect ui empty.hint.0 == shift+tempo: clock list

press synth                                      # from another mode too
down shift
press tempo
up shift
expect ui bar.crumbs == synth / clocks
expect ui list.selected == none
expect ui list.value == in use

turn enc4 1                                      # the clock again: the tempo is the core's, as it was left
expect ui list.selected == tick
press enc4
expect ui bar.crumbs == tempo / tick
expect ui encoder.enc1 == 125.0
