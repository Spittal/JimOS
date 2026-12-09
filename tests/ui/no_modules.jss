# JimOS with no modules (ADR 0018; the owner, 2026-12-08: "JimOS should run, albeit without much functionality, with
# zero modules"): the screen says no modules are installed and how to add them, every key is safe, the settings and
# disk mode still work, the audio is silent and on time. A module copied in plays at once; removed, the page comes
# back. Run: jimos test. Golden: golden/no-modules.png, looked at before committing.

boot seed none
expect log no modules installed: add them in disk mode (modules/<kind>/) or with jimos module install
expect ui empty == no modules installed
expect ui empty.hint.0 == copy .jmod files into modules/<kind>/
expect ui bar.crumbs == synth / no modules
expect screen golden/no-modules.png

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
expect ui empty == no inputs              # the inputs list: none to use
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
store put build:jmod/org.jimos.gears.jmod modules/synth/org.jimos.gears.jmod
wait 1500ms
expect log loaded org.jimos.gears (disk)
expect ui bar.crumbs == synth / gears
down c4
wait 300ms
expect audio active
up c4

# Removed again: back to none, silent
store rm modules/synth/org.jimos.gears.jmod
wait 1500ms
expect log unloaded org.jimos.gears: its file is gone
expect ui empty == no modules installed
down c4
wait 300ms
expect audio silent
up c4
