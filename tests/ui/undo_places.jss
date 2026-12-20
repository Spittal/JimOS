# A module put in a place takes the place's steps with it (the owner, 2026-12-20: loading another multitrack or
# master "just wipe[s] out the old modules"): the history keeps only what can still be undone where it was made.
# On the core's test multitracks (tests/modules/reel.c: "clean heads" a step through the history service).
boot seed tests-two
press synth
turn enc1 2                                 # the synth's level: a step that stays
wait 1s
down shift
press help
up shift
turn enc4 6
expect ui left.selected == reel
press enc4
turn enc4 2
press enc3                                  # clean heads: the multitrack's step
expect ui right.2 == clean heads: cleaned
wait 100ms
down shift
down stop
wait 600ms
expect ui list.rows == 3
expect ui row.2 == reel: clean heads
up stop
up shift
expect no ui undo                           # let go where it opened: nothing changes

# Another multitrack: the old one's step leaves the history
press synth
down shift
press tape
up shift
expect ui bar.crumbs == multitrack / multitracks
turn enc4 1
expect ui list.selected == reel 2
press enc4
expect ui bar.crumbs == multitrack / reel 2
press synth                                 # and back, before the history is looked at: the reel is a new one,
down shift                                  # its old step not its own
press tape
up shift
turn enc4 -1
expect ui list.selected == reel
press enc4
expect ui bar.crumbs == multitrack / reel
down shift
down stop
wait 600ms
expect ui list.rows == 2
expect ui row.1 == tone: level
up stop
up shift
