# JimOS with no modules (ADR 0018; the owner, 2026-12-08: "JimOS should run, albeit without much functionality, with
# zero modules"): the screen says no modules are installed and how to add them, every key is safe, the settings and
# disk mode still work, the audio is silent and on time. A module copied in plays at once; removed, the page comes
# back. With one synth installed, every other key that opens a module says none of its kind is installed (the owner,
# 2026-12-09), each page safe to press anything on. Run: jimos test. Goldens: golden/no-modules.png,
# golden/no-mixer.png, golden/no-effects-installed.png, looked at before committing.

boot seed none
expect log no modules installed: add them in disk mode (modules/) or with jimos module install
expect ui empty == no modules installed
expect ui empty.hint.0 == copy .jmod files into modules/
expect ui bar.crumbs == multitrack / no modules   # the OS starts on tape (the owner, 2026-12-09)
expect screen golden/no-modules.png
press synth
expect ui bar.crumbs == synth / no modules

# Every key: nothing to play, nothing breaks
down c4
down e4
wait 300ms
expect audio silent
up c4
up e4
press drum
expect ui bar.crumbs == drum / no modules
press tape
press rec
press play
press stop
press mixer
press t1
press t2
press t3
press t4
down shift
press t3
up shift
press tempo
press usb
press mic
down shift
press mic
up shift
expect ui empty == no inputs installed    # the inputs list: none to use
press enc1
turn enc1 5
turn enc4 -3
press enc4
press help
expect ui empty == no modules installed
expect audio silent

# The settings, and disk mode from the storage page
press synth
down shift
press help
up shift
expect ui row.3 == storage
turn enc4 3
press enc4
expect ui bar.crumbs == settings / storage
press enc1
press enc1

# A synth copied in (as in disk mode): it plays at once, in the synth's place
press synth
store put build:jmod/org.jimos.gears.jmod modules/org.jimos.gears.jmod
wait 1500ms
expect log loaded org.jimos.gears (disk)
expect ui bar.crumbs == synth / gears
down c4
wait 300ms
expect audio active
up c4

# Only a synth: every other key that opens a module says none of its kind is installed, and how to add one; on each,
# every key and encoder does nothing harmful
press drum
expect ui empty == no drums installed
press tape
expect ui empty == no tape installed
expect ui empty.hint.0 == copy .jmod files into modules/
press mixer
expect ui bar.crumbs == master
expect ui empty == no mixer installed
expect ui empty.hint.1 == in disk mode: shift + help, storage
expect screen golden/no-mixer.png
press t1
turn enc1 3
press enc4
expect ui empty == no mixer installed
press t3
expect ui empty == no effects installed      # the master's effects: none to add
press tempo
expect ui bar.crumbs == tempo
expect ui empty == no clock installed
turn enc1 2
press enc1
press tempo                                  # again: back
expect ui bar.crumbs == master / no effects
press usb
expect ui bar.crumbs == album
expect ui empty == no recorder installed
press rec
press play
press stop
down shift
press usb
up shift
expect ui empty == no recorders installed    # the recorders list
press enc4
press enc1
press mic
expect ui bar.crumbs == input
expect ui empty == no inputs installed
turn enc2 4
press enc2
press mic
press synth
expect ui bar.crumbs == synth / gears
press seq
expect ui bar.crumbs == sequencer / none
expect ui empty == no sequencers installed
down c4
wait 100ms
expect audio active                          # the keyboard still plays the synth
up c4
press seq
expect ui empty == no sequencers installed
down shift
press seq
up shift
expect ui empty == no sequencers installed   # the sequencers list
press enc4
press enc1
press synth
press t3
expect ui bar.crumbs == synth / no effects
expect ui empty == no effects installed
expect screen golden/no-effects-installed.png
down shift
press t3
up shift
expect ui empty == no effects installed      # the effects list: nothing to add
press enc4
press enc4
turn enc4 2
press enc1
press t4
expect ui empty == no modulators installed
down shift
press t4
up shift
expect ui empty == no modulators installed   # the modulators list
press enc4
press enc4
press enc1
press synth
down shift
press help
up shift
turn enc4 4
expect ui list.selected == utilities
press enc4
expect ui bar.crumbs == settings / utilities
expect ui empty == no utilities installed
press enc4
turn enc4 1
press synth
expect ui bar.crumbs == synth / gears
down c4
wait 300ms
expect audio active
up c4

# Removed again: back to none, silent
store rm modules/org.jimos.gears.jmod
wait 1500ms
expect log unloaded org.jimos.gears: its file is gone
expect ui empty == no modules installed
down c4
wait 300ms
expect audio silent
up c4
