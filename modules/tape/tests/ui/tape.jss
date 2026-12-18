# The tape (tape.md T2): record what is heard on a track, go back, play it.

press tape
wait 1s                           # the tape's table is read from the storage first (E303)
expect ui bar.crumbs == multitrack / tape
expect ui tape.transport == stop
expect ui tape.track == 1
press t2
expect ui tape.track == 2
down shift
press t2                          # shift + T1-T4: tracks 5-8 (the owner, 2026-12-04, the latch gone)
up shift
expect ui tape.track == 6
press t1
expect ui tape.track == 1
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
expect ui help.scroll == 0/22
expect ui hint.20 == 1: track 1 | shift: 5
expect ui hint.0 == blue turn: scrub | shift: slide take
expect ui hint.2 == green click: count in | shift: loop overdub
expect ui hint.4 == orange turn: rec level | shift: zoom
turn enc4 9
wait 100ms
expect ui help.scroll == 9/22
expect ui hint.11 == in: loop in
expect ui hint.13 == loop: loop on/off | shift: loop the take
expect ui hint.12 == out: loop out
turn enc4 20
wait 100ms
expect ui help.scroll == 22/22
expect ui hint.23 == 4: track 4 | shift: 8
expect ui hint.29 == version 1.0.0, bundled with JimOS  # issue #104: its version and where its file came from (the seed rules wrote it)
expect ui hint.27 == hold a track key, press its pair's:    # E353: two keys link a stereo pair
expect ui hint.28 == a stereo pair (1-2, 3-4, 5-6, 7-8)
up help
expect ui tape.time == 0:00.6               # blue scrolled the help, not the tape
down help
wait 100ms
expect ui help.scroll == 0/22               # help opens at its top
up help
