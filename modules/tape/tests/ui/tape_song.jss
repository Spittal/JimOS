boot seed bundled   # TODO: among the bundled set still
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
module load build:jmod/org.jimos.tape.jmod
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
module load build:jmod/org.jimos.tape.jmod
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

# Track 2 erased: its chunks leave the storage after the table (the first take's stay)
down shift
press stop
up shift
expect ui tape.say == erase track? 1-8
press t2                          # shift + stop, then the track's key
wait 2s
expect no store tape/00/0003
expect no store tape/00/0004
expect store tape/00/0002         # (the first take's end is in it)
expect store tape/00/0001
press t2
expect ui tape.takes == 0
press t1
expect ui tape.takes == 1
