# The tape kept on the storage (E303; tape.md, "The six-minute tape: the design"): what is recorded goes to the
# storage chunk by chunk, then the table; the tape started again (its module replaced: as after a power-off) reads
# it back; far along the tape, at 5:31, a take is recorded, wound away from and back to, and is there.

press tape
wait 1s                           # the tape's table is read from the storage first
expect ui tape.say == none
expect no store tape/table

down c4                           # a take on track 1, 0:00-0:03
down rec
press play
up rec
wait 3s
press stop
press stop
up c4
wait 1s                           # the chunks, then the table
expect store tape/00/0000         # 131,072 samples and a bit: chunks 0, 1 and 2
expect store tape/00/0001
expect store tape/00/0002
expect no store tape/00/0003
expect store tape/table

# Started again: the tape as it was
module load self
wait 1s
expect ui tape.say == none
down stop
press left                        # stop + left: the tape's start
up stop
expect ui tape.takes == 1
expect ui tape.take == 0:00.0-0:03.0
press play
wait 1s
expect audio active               # and it plays
press stop
press stop

# Far along the tape: fast forward for 41.25 s, to 5:31, a take there
down right
wait 41250ms
up right
expect ui tape.time == 5:31.0
press t2
down e4
down rec
press play
up rec
wait 4s
press stop
press stop
up e4
wait 1s
expect store tape/00/0004         # the pool goes on from the first take: chunks 2 to 4
expect no store tape/00/0005
down stop
press left
up stop
expect ui tape.time == 0:00.0
down right                        # wound back to it
wait 41500ms
up right
expect ui tape.time == 5:32.0
wait 500ms
expect ui tape.take == 5:31.0-5:35.1
press play
wait 1s
expect audio active               # it is there
press stop
press stop

# Started again once more: both takes, and the far one plays
module load self
wait 1s
down stop
press right                       # stop + right: the end of the last take
up stop
expect ui tape.time == 5:35.1
expect ui tape.takes == 1
down shift
press play                        # backwards into it
up shift
wait 1s
expect audio active
press stop
press stop
down shift
press play                        # forwards again
up shift
press stop
press stop

# The tape erased (settings, "erase tape", pressed twice: issue #127). The erase is a step that can be undone, so
# every take's chunks stay on the storage while it is in the history; undone, the takes are back, from them.
down shift
press help
up shift
turn enc4 5
expect ui left.selected == tape
press enc4
turn enc4 3
press enc3
press enc3
expect ui right.selected == erase tape: erased
press tape
wait 2s
expect store tape/00/0000         # kept: the erase can be undone
expect store tape/00/0004
expect ui tape.takes == 0
press t1
expect ui tape.takes == 0
down shift                        # undone: both takes back on the tape
press stop
up shift
expect ui popup.label == tape: erase tape
expect ui tape.takes == 1
press t2
expect ui tape.takes == 1
down stop
press left
up stop
press t1
press play
wait 1s
expect audio active               # the first take plays, from the storage's chunks
press stop
press stop
