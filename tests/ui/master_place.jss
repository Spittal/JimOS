# The master module (ADR 0020, section 3 as amended 2026-12-09; E300): mixer mode's T2 is the place of a module of
# the type master, shift + T2 the list of those installed with "none" first. Nothing ships in it: the place
# is empty until one is installed (`jimos module new NAME --kind master` writes a working one); the first of the
# list then fills it, as any place, and "none", once chosen, is kept (tests/live/empty). T3 is the
# master's effects rack and T4 its modulators, as before; the EQ is an effect as any other, in no place by default.
# Run: jimos test.

# Nothing installed for the place: T2 says so, and how to add one; its list is the same page
boot seed tests                             # the core's test modules (tests/modules)
press mixer
expect ui bar.crumbs == master / desk
press t2
expect ui bar.crumbs == master
expect ui empty == no masters installed
expect ui empty.hint.0 == copy .jmod files into modules/
turn enc1 5                                      # every key on it does nothing harmful
press enc4
expect ui empty == no masters installed
down shift
press t2
up shift
expect ui bar.crumbs == master / masters
expect ui empty == no masters installed
expect no ui list.selected
press enc4                                       # nothing to choose
press enc1                                       # blue: back to T2's page
expect ui bar.crumbs == master
press t3                                         # the master's effects rack: empty on a fresh unit (the EQ isn't put there)
expect ui bar.crumbs == master / no effects
down help                                        # help: mixer mode's four keys by what each holds, shift + each its list
expect ui help == master / no effects
expect ui hint.0 == 1: mixer | shift: list
expect ui hint.1 == 2: master | shift: list
expect ui hint.2 == 3: effects | shift: list
expect ui hint.3 == 4: mods | shift: list
up help
press t4                                         # the master's modulators
expect ui bar.crumbs == master / no modulators
press t1
expect ui bar.crumbs == master / desk
expect no log source: eq                         # nothing puts the EQ anywhere
