# The master secondary (ADR 0020, section 3 as amended 2026-12-09; E300): mixer mode's T2 is the place of a module of
# the type master-secondary, shift + T2 the list of those installed with "none" first. Nothing ships in it: the place
# is empty until the owner chooses one. T3 is the master's effects rack and T4 its modulators, as before; the EQ is an
# effect as any other, in no place by default. trim (modules/trim) is the type's example: a level on the master after
# its effects. Run: jimos test. Goldens: golden/master-secondary-*.png, looked at before committing.

# Nothing installed for the place: T2 says so, and how to add one; its list is the same page
press mixer
expect ui bar.crumbs == master / mixer
press t2
expect ui bar.crumbs == secondary
expect ui empty == no secondary installed
expect ui empty.hint.0 == copy .jmod files into modules/
expect screen golden/master-secondary-none.png
turn enc1 5                                      # every key on it does nothing harmful
press enc4
expect ui empty == no secondary installed
down shift
press t2
up shift
expect ui bar.crumbs == master / secondary
expect ui empty == no secondary installed
expect no ui list.selected
press enc4                                       # nothing to choose
press enc1                                       # blue: back to T2's page
expect ui bar.crumbs == secondary
press t3                                         # the master's effects rack: empty on a fresh unit (the EQ isn't put there)
expect ui bar.crumbs == master / no effects
down help                                        # help: mixer mode's four keys by what each holds, shift + each its list
expect ui help == master / no effects
expect ui hint.0 == 1: mixer | shift: list
expect ui hint.1 == 2: secondary | shift: list
expect ui hint.2 == 3: effects | shift: list
expect ui hint.3 == 4: mods | shift: list
expect screen golden/master-secondary-keys.png
up help
press t4                                         # the master's modulators
expect ui bar.crumbs == master / no modulators
press t1
expect ui bar.crumbs == master / mixer
expect no log source: eq                         # nothing puts the EQ anywhere

# One installed: it loads isolated and is put nowhere; T2 says none is chosen and points at the list
store put build:jmod/org.jimos.trim.jmod modules/org.jimos.trim.jmod
wait 1500ms
expect log module: loaded org.jimos.trim (disk), isolated
expect no log source: trim
press t2
expect ui bar.crumbs == secondary / none
expect ui empty == no secondary
expect ui empty.hint.0 == shift+2: secondary list
expect screen golden/master-secondary-empty.png

# Shift + T2: the list: "none" (in use), then the installed ones
down shift
press t2
up shift
expect ui bar.crumbs == master / secondary
expect ui list.rows == 2
expect ui list.selected == none
expect ui list.value == in use
turn enc4 1
expect ui list.selected == trim
expect ui list.value != in use
expect screen golden/master-secondary-list.png
press enc4                                       # an orange click: used, its page (the kit's blocks, from its parameter)
expect log source: trim
expect ui bar.crumbs == secondary / trim
expect ui block.enc1.label == level
expect ui block.enc1 == 100
expect screen golden/master-secondary-trim.png

# Its process() is on the master: a note is heard through it; turned to nothing, the master is silent
press synth
down c4
wait 300ms
expect audio active
press mixer
press t2
expect ui bar.crumbs == secondary / trim
turn enc1 -100                                   # blue: its level, to 0
expect ui block.enc1 == 0
wait 300ms
expect audio silent                              # the note still held: the master secondary comes after everything
turn enc1 100
wait 300ms
expect audio active
up c4

# Help on its page: its parameters by name, then its notes
down help
expect ui help == secondary / trim
expect ui hint.0 == blue turn: level
expect screen golden/master-secondary-help.png
up help

# The other keys leave it, and it stays chosen
press t3
expect ui bar.crumbs == master / no effects
down help
expect ui hint.1 == 2: trim | shift: list
up help
press t1
expect ui bar.crumbs == master / mixer
down shift
press t2
up shift
expect ui list.selected == trim
expect ui list.value == in use

# "none": the place emptied, the master as it was
turn enc4 -1
expect ui list.selected == none
press enc4
expect log source: none
expect ui bar.crumbs == secondary / none
expect ui empty == no secondary
press synth
down c4
wait 300ms
expect audio active
up c4
wait 1s

# Chosen again, then its file removed: the place is empty and T2 says none is installed
press mixer
down shift
press t2
up shift
turn enc4 1
press enc4
expect ui bar.crumbs == secondary / trim
store rm modules/org.jimos.trim.jmod
wait 1500ms
expect log unloaded org.jimos.trim: its file is gone
expect ui bar.crumbs == secondary
expect ui empty == no secondary installed
down shift
press t2
up shift
expect ui bar.crumbs == master / secondary
expect ui empty == no secondary installed
press enc1
press synth
down c4
wait 300ms
expect audio active                              # and the master's sound goes on without it
up c4
