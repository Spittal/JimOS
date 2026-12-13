# Room for 128 modules (the owner, 2026-12-12: "48 limit should be 128"; JIM_ISOLATED_MAX, jim/isolate.h). The set
# "many" is 128 module files, every one isolated: the set "tests" (18) and 110 more of the core's test modules built
# under other ids and names (tests/modules/CMakeLists.txt): 60 effects "fx 1" to "fx 60", 30 synths "syn 1" to
# "syn 30", 20 utilities "util 1" to "util 20". They all load; every list holds every module of its kind, in the
# lists' order, and scrolls; each can be used. The 129th is refused, in the log and on screen, however it comes, and
# has room again once one of the 128 is gone. Run: jimos test. No golden.
boot seed many
wait 1s
expect log 128 modules loaded from the modules folder
expect no log refused

# the synth channel: 32 engines; a fresh load takes the list's first, and the last can be chosen and plays
press synth
expect ui bar.crumbs == synth / syn 1
down shift
press t1
up shift
expect ui list.rows == 32
expect ui list.selected == syn 1
expect ui list.value == in use
turn enc4 9
expect ui list.selected == syn 10             # a number in a name as a number: after "syn 9"
turn enc4 100
expect ui list.selected == tone 2             # the last of the 32
press enc4
expect ui bar.crumbs == synth / tone 2
down c4
wait 300ms
expect audio active
up c4

# the sound browser's instruments column: the same 32
down shift
press s1
up shift
expect ui left.rows == 32
expect ui left.selected == tone 2
press enc1

# the effects a chain may add: 62 (the 60, then gain and gain 2); the last is added
down shift
press t3
up shift
press enc4
expect ui right.rows == 62
expect ui right.selected == fx 1
turn enc4 59
expect ui right.selected == fx 60
turn enc4 100
expect ui right.selected == gain 2
press enc4
wait 100ms
expect log added gain 2

# the utilities: 22 (card, count, then the 20); the last opens
down shift
press help
up shift
turn enc4 4
press enc4
expect ui list.rows == 22
expect ui list.selected == card
turn enc4 100
expect ui list.selected == util 20
press enc4
wait 400ms
expect ui bar.crumbs == utilities / util 20
press enc1
press synth

# the 129th: refused, pushed into RAM
module load build:jmod/many/test.many.over.jmod
wait 200ms
expect log test.many.over refused: too many isolated modules
expect ui bar.status == refused: too many isolated modules
expect no log loaded test.many.over
# and copied into the modules folder
wait 5s
store put build:jmod/many/test.many.over.jmod modules/test.many.over.jmod
wait 1s
expect log modules/test.many.over.jmod refused: too many isolated modules
expect ui bar.status == module refused: too many isolated modules

# one of the 128 removed: there is room for it
store rm modules/test.many.fx60.jmod
wait 1s
expect log unloaded test.many.fx60
press drum                                    # its isolation closes once a few frames have been drawn after it
press synth                                   # goes (modules.c's FRAMES_AFTER): a still screen draws none
press drum
press synth
module load build:jmod/many/test.many.over.jmod
wait 200ms
expect log loaded test.many.over (sim), isolated
down shift
press t3
up shift
turn enc4 100
press enc4
expect ui right.rows == 62                    # fx 60 gone, "over" there
expect no log stopped
