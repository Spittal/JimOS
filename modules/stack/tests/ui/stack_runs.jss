# The stack's second page (E271; ADR 0019 and ADR 0020 section 1 as amended, E276): each installed module and how it
# runs. Orange turns to it and scrolls it, as every list; turned back past its first row it is the field again. A
# row's value: "privileged" (its manifest declares it: no kind needs to since E288), or for a module that runs
# isolated what it declares that keeps or changes something on the unit ("storage", "screen-set", "time-set"), or "isolated" when it declares neither. Nothing is granted, on the unit or
# from a computer: the page shows what each module's manifest says. The stack itself runs isolated (E288): what is
# installed comes to it as the system service's copies, not as the modules' descriptors.
# The modules here: the stack and the test modules of the other kinds (tests/modules), none of which declares
# anything; so two of the test modules' other files are pushed: card (a utility, so not here until then) under a
# manifest that declares itself privileged, and gain under one that declares screen-set. The rows are the field's
# kinds one after another, each kind's modules by name. Run: jimos module test stack.

wait 700ms
module load build:jmod/test/test.card-9.0.0.jmod
module load build:jmod/test/test.gain-3.0.0.jmod
wait 200ms
expect log module: loaded org.jimos.stack (disk), isolated

down shift
press help
up shift
turn enc4 4
press enc4                       # the utilities, by name: card, stack
turn enc4 1
expect ui list.selected == stack
press enc4
expect ui bar.crumbs == utilities / stack
expect ui stack.step == 0

turn enc4 1                      # orange: the second page, its first row
expect ui stack.page == runs
expect ui list.rows == 18
expect ui list.selected == tone
expect ui list.value == isolated
turn enc4 6
expect ui list.selected == reel
expect ui list.value == isolated
turn enc4 4                      # orange scrolls it: to the gain, whose pushed file declares screen-set
expect ui list.selected == gain
expect ui list.value == screen-set
expect screen golden/stack-runs.png
turn enc4 6                      # the utilities, by name: the card, declared privileged, then the stack
expect ui list.selected == card
expect ui list.value == privileged
turn enc4 -16
expect ui list.selected == tone
turn enc4 -1                     # back past the first row: the field
expect no ui stack.page
expect ui stack.step == 0

down help
expect ui hint.2 == orange turn: runs
up help
