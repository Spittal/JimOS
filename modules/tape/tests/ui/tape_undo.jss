# The tape's undo (issue #127; the owner, 2026-12-20): through the history service a take is a step, named by its
# track; an edit is a step; the speed once its turns rest. Shift + stop takes back the last; held, the history.

press tape
wait 1s                           # the tape's table is read from the storage first (E303)
down c4                           # a take on track 1
down rec
press play
up rec
wait 1s
press stop
press stop
up c4
wait 200ms                        # the main loop makes the step
expect ui tape.takes == 1
down shift                        # undone: the take comes off the tape
press stop
up shift
expect ui popup.label == tape: record 1
expect ui undo == undo
expect ui tape.takes == 0
down shift                        # held: the history; down, done again
down stop
wait 600ms
expect ui modal == history
expect ui row.1 == tape: record 1
expect ui list.selected == start
turn enc4 1
up stop
up shift
expect ui redo == redo
expect ui tape.takes == 1

# An edit: lift, undone, the take back where it was
down stop
press left                        # stop + left: the tape's start
up stop
press lift
wait 200ms
expect ui tape.takes == 0
down shift
press stop
up shift
expect ui popup.label == tape: lift
expect ui tape.takes == 1
expect ui tape.take == 0:00.0-0:01.0

# The speed: one step once it rests, its turns together
turn enc3 2
turn enc3 1
expect ui tape.speed == +3 st
wait 1s
down shift
press stop
up shift
expect ui popup.label == tape: speed
expect ui tape.speed == 0 st
expect screen golden/tape-undo.png
