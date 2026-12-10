# The stack's second page (E271; ADR 0019 and ADR 0020 section 1 as amended, E276): each installed module and how it
# runs. Orange turns to it and scrolls it, as every list; turned back past its first row it is the field again. A
# row's value: "privileged" (its manifest declares it: no kind needs to since E288, so here the drive's code under a
# manifest that does), or for a module that runs isolated what it declares that keeps or changes something on the unit
# ("storage", "screen-set", "time-set"), or "isolated" when it declares neither. Nothing is granted, on the unit or
# from a computer: the page shows what each module's manifest says. The stack itself runs isolated (E288): what is
# installed comes to it as the system service's copies, not as the modules' descriptors.
# The modules here: keep (modules/keep), which declares storage, and the drive declared privileged.
# Run: jimos test.

wait 700ms
module load build:jmod/org.jimos.keep.jmod
module load build:jmod/test/drive-4.0.0.jmod
wait 200ms
expect log module: loaded org.jimos.stack (disk), isolated

down shift
press help
up shift
turn enc4 4
press enc4                       # the utilities
turn enc4 1
expect ui list.selected == stack
press enc4
expect ui bar.crumbs == utilities / stack
expect ui stack.step == 0

turn enc4 1                      # orange: the second page, its first row
expect ui stack.page == runs
expect ui list.rows == 40
expect ui list.selected == gears
expect ui list.value == isolated
turn enc4 14
expect ui list.selected == tape
expect ui list.value == isolated
turn enc4 6                      # past the eq, the master bus place's (given before the effects)
expect ui list.selected == drive
expect ui list.value == privileged
turn enc4 9                      # orange scrolls it: to keep, which declares storage
expect ui list.selected == keep
expect ui list.value == storage
expect screen golden/stack-runs.png
turn enc4 60                     # the end
expect ui list.selected == clock
expect ui list.value == time-set
turn enc4 -39
expect ui list.selected == gears
turn enc4 -1                     # back past the first row: the field
expect no ui stack.page
expect ui stack.step == 0

down help
expect ui hint.2 == orange turn: runs
up help
