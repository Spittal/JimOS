# The stack's second page (E271; ADR 0020, section 1): each installed module and how it runs. Orange turns to it and
# scrolls it, as every list; turned back past its first row it is the field again. A row's value: "privileged" (the
# default set: JimOS's own files, granted when the firmware seeded them), or for a module that runs isolated what it
# asks of the owner, each granted ("storage") or not ("no storage"); "open" when it asks nothing.
# The module here is keep (modules/keep), which asks for storage: pushed without the grant, then with it.
# Granting isn't done on the unit: `jimos module install DIR --grant storage` from a computer.
# Run: jimos test.

wait 700ms
module load build:jmod/org.jimos.keep.jmod
wait 200ms
expect log org.jimos.keep: not given, until the owner grants it: storage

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
expect ui stack.page == grants
expect ui list.rows == 37
expect ui list.selected == gears
expect ui list.value == privileged
turn enc4 27                     # orange scrolls it: to keep, which asks for storage and wasn't granted it
expect ui list.selected == keep
expect ui list.value == no storage
expect screen golden/stack-grants.png
module load build:jmod/org.jimos.keep.jmod grant storage   # the owner's grant (here to the pushed copy)
wait 200ms
turn enc4 1
turn enc4 -1
expect ui list.selected == keep
expect ui list.value == storage
turn enc4 60                     # the end
expect ui list.selected == stack
expect ui list.value == privileged
turn enc4 -36
expect ui list.selected == gears
turn enc4 -1                     # back past the first row: the field
expect no ui stack.page
expect ui stack.step == 0

down help
expect ui hint.2 == orange turn: grants
up help
