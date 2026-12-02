# The tape (tape.md T2): record what is heard on a track, go back, play it.

press tape
expect ui bar.crumbs == multitrack / tape
expect ui tape.transport == stop
expect ui tape.track == 1
down shift
press t2                          # shift + T1-T4: tracks 5-8
up shift
expect ui tape.track == 6
press t1
expect ui tape.track == 1

down c4                           # the synth plays
wait 100ms
down rec
press play                        # record + play: recording on track 1
up rec
expect ui tape.transport == rec
wait 2s
press stop
up c4
expect ui tape.transport == stop
expect ui tape.time == 0:02.0
expect screen golden/tape-recorded.png
wait 2s
expect audio silent               # the synth has stopped

down stop
press left                        # stop + left: the start
up stop
expect ui tape.time == 0:00.0
press play
wait 500ms
expect audio active               # the tape plays back what was recorded
