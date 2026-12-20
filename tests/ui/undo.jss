# The undo (issue #127; the owner, 2026-12-20): shift + stop, from any page. A tap takes back the last step and says
# which, big in the middle; held, the history is a list, orange moves its marker (down: further back, up: done again)
# and letting go of stop goes there. A step is a parameter's turn, the core's own record: one turn is one step until
# it settles or something else is touched. On the core's test synth (tests/modules/tone.c: level, shape).
boot seed tests
press synth
expect ui encoder.enc1 == 70
down shift                                  # nothing done yet: nothing to undo
press stop
up shift
expect ui undo == undo
expect ui popup.label == nothing to undo

turn enc1 3                                 # level: one turn, three detents, one step
turn enc1 2
expect ui encoder.enc1 == 75
wait 1s                                     # settled
turn enc1 5                                 # a second step
expect ui encoder.enc1 == 80
press t2                                    # something else touched: the next turn is a new step
press synth
turn enc2 4                                 # shape
expect ui label.enc2 == shape
wait 1s

down shift                                  # a tap: the shape's turn undone
press stop
up shift
expect ui undo == undo                      # "undo" big, the step small above it
expect ui popup.label == tone: shape
expect ui encoder.enc1 == 80
expect screen golden/undo-popup.png
expect log undo: tone: shape

down shift                                  # again: level's second step
press stop
up shift
expect ui popup.label == tone: level
expect ui encoder.enc1 == 75

# Held: the history, help's box over the page, read upwards (the owner, 2026-12-20): start at the top, then level
# (done: the marker), level (undone), shape (undone) at the bottom, the newest
down shift
down stop
wait 600ms
expect ui bar.mode == history
expect ui modal == history
expect ui list.rows == 4
expect ui row.0 == start
expect ui row.1 == tone: level
expect ui row.3 == tone: shape
expect ui list.selected == tone: level
expect screen golden/undo-list.png
turn enc4 2                                 # down: both done again
expect ui list.selected == tone: shape
up stop
up shift
expect no ui list.rows
expect ui redo == redo                      # the pop-up: done again
expect ui popup.label == tone: shape
expect ui encoder.enc1 == 80

# Held, down to the start: every step undone, in order
down shift
down stop
wait 600ms
turn enc4 -9                                # up past the top: the start
expect ui list.selected == start
up stop
up shift
expect ui encoder.enc1 == 70
expect ui popup.label == tone: level

# Back in time, then a change: what was undone is gone
turn enc2 1
wait 1s
down shift
down stop
wait 600ms
expect ui list.rows == 2
expect ui row.1 == tone: shape
expect ui list.selected == tone: shape
up stop                                     # let go where it opened: nothing changes
up shift
expect no ui undo

# A module's own step (the history service): the core's test multitrack (tests/modules/reel.c) makes "clean heads" a
# step from background(); the core sends it back to undo it or do it again, and says when it leaves the history.
down shift
press help
up shift
turn enc4 6                                 # its row in the settings
expect ui left.selected == reel
press enc4
turn enc4 2
press enc3                                  # clean heads: a step
expect ui right.2 == clean heads: cleaned
wait 100ms
down shift
press stop
up shift
expect ui undo == undo
expect ui popup.label == reel: clean heads
expect screen golden/undo-settings.png     # the pop-up shows over the settings as over any page
expect ui right.2 == clean heads: ready     # the module put it back
down shift                                  # held: it is in the list, undone; up, done again
down stop
wait 600ms
expect ui list.selected == tone: shape      # the marker on what is done: the step before it
turn enc4 1                                 # down: the newest, done again
expect ui list.selected == reel: clean heads
up stop
up shift
expect ui redo == redo
expect ui right.2 == clean heads: cleaned
down shift
press stop
up shift
expect ui right.2 == clean heads: ready
press synth                                 # a new step: the undone one leaves the history
turn enc1 2
press tape
expect ui reel.gone == 1

# A step whose module left its place leaves the history: a tap then takes back the step before it (counted from the
# history once those are gone). Sound 5 is tone 2, sound 1 tone: a turn on each, then back to sound 5.
press synth
press s5
turn enc1 2                                 # tone 2's level: a step
wait 1s
press s1
turn enc1 2                                 # tone's level: a step
wait 1s
press s5                                    # tone is no longer in the synth's place: its step is gone
down shift
press stop
up shift
expect ui popup.label == tone 2: level
