# The tape (tape.md T2): record what is heard on a track, go back, play it.

press tape
expect ui bar.crumbs == multitrack / tape
expect ui tape.transport == stop
expect ui tape.track == 1
press t2
expect ui tape.track == 2
press t2                          # a track's key again: the other four (the owner, 2026-12-04), its 6
expect ui tape.track == 6
expect ui tape.bank == 5-8
press t1
expect ui tape.track == 5
press t1                          # and back
expect ui tape.track == 1
expect ui tape.bank == 1-4
down shift                        # shift held: the lanes shift + lift takes, all eight, lit
expect ui tape.lit == 8
up shift
expect ui tape.lit == 1

down c4                           # the synth plays
wait 100ms
down rec
press play                        # record + play: recording on track 1
up rec
expect ui tape.transport == rec
wait 2s
press stop                        # the reels run down (the owner: "like the weight of a vinyl deck")
up c4
expect ui tape.transport == stop
wait 1s
expect ui tape.time == 0:02.4     # 0.37 s on from where stop was pressed, at rest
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

# E104: the tape's help: its encoders, then every key it uses as its icon (in, out, loop, the tape tricks, lift, drop,
# split), the T keys along the bottom; orange scrolls what doesn't fit
press tape
press stop
press stop                        # again while running down: at rest at once
expect ui tape.time == 0:00.6
down help
wait 100ms
expect ui help == multitrack / tape
expect ui help.scroll == 0/19
expect ui hint.20 == 1: track 1
expect ui hint.0 == blue turn: scrub | shift: slide take
expect ui hint.2 == green click: count in | shift: loop overdub
expect ui hint.4 == orange turn: rec level | shift: zoom
turn enc4 9
wait 100ms
expect ui help.scroll == 9/19
expect ui hint.11 == in: loop in
expect ui hint.13 == loop: loop on/off | shift: loop the take
expect ui hint.12 == out: loop out
turn enc4 20
wait 100ms
expect ui help.scroll == 19/19
expect ui hint.19 == split: split take | shift: join
expect ui hint.25 == playing: hold rec to record
up help
expect ui tape.time == 0:00.6               # blue scrolled the help, not the tape
down help
wait 100ms
expect ui help.scroll == 0/19               # help opens at its top
up help
