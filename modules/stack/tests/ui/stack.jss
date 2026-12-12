boot seed bundled   # TODO: among the bundled set still
# Stack, a utility (ABI 7 amendment; the owner's design, 2026-12-07, tools/mockups/stack.html): what JimOS is and what
# is installed on it. Settings, "utilities", then "stack". It opens on the three principles; blue's first detent
# scrolls them away to the foundation, each after drops the next installed module as a tower and turns the field; past
# the end blue only spins it, and turned back from there the first detent takes the last tower off.

down shift
press help
up shift
turn enc4 4
press enc4                       # the utilities
expect ui list.rows == 3            # the safe-area finder, the stack, the clock (E278)
expect ui list.selected == safe area
expect ui row.2 == clock
turn enc4 1
expect ui list.selected == stack
press enc4
expect log utilities: open stack
expect ui bar.crumbs == utilities / stack
expect ui bar.back == blue
expect ui stack.step == 0
expect ui stack.principle == audio and visual
expect screen golden/stack-principles.png

turn enc1 1                      # the principles scroll away: the foundation and what the core is
wait 1s
expect ui stack.step == 1
expect ui stack.towers == 0
expect no ui stack.principle
expect screen golden/stack-foundation.png

turn enc1 4                      # four towers: the synths first
wait 2s
expect ui stack.towers == 4
expect screen golden/stack-synths.png

turn enc1 41                     # every one (43 installed), then 2 detents of spin past the end
wait 3s
expect ui stack.towers == 43
expect ui stack.newest == clock
expect ui stack.spin == 2
expect screen golden/stack-all.png
turn enc1 -1                     # back: the last tower comes off at once, however far it spun
expect ui stack.towers == 42
expect ui stack.newest == stack
expect ui stack.spin == 2

down help                        # help: blue's click back, its turn, its notes
expect ui help == utilities / stack
expect ui hint.0 == blue turn: build
expect ui hint.1 == blue click: back
expect ui hint.2 == orange turn: runs
expect ui hint.3 == jimos and what is installed on it
up help

press enc1                       # a blue click: back to the list
expect log utilities: closed
expect ui list.selected == stack
press enc1                       # and again: settings' rows
expect ui list.selected == utilities
press synth
expect ui bar.mode == synth
