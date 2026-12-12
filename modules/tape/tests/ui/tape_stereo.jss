boot seed bundled   # TODO: among the bundled set still
# E353: the tape in stereo by pairs. Track 1's key held and track 2's pressed links the two (the same again: no
# longer); recording onto either records the live sound's left into track 1 and its right into track 2, and the edits
# act on both. The tape tells the core (the tracks service's `stereo`), and the mixer pans the pair hard left and right:
# orange moves both levels, white is the pair's balance.

press tape
wait 1s                           # the tape's table is read from the storage first (E303)
down t1
press t2                          # held 1, pressed 2: tracks 1-2 a stereo pair
up t1
expect ui tape.stereo == 1-2
expect ui tape.track == 1         # the first held stays chosen
expect ui tape.popup == stereo
expect screen golden/tape-stereo-linked.png
wait 1500ms                       # the pop-up gone

down c4                           # a take on the pair, 0:00-0:02
down rec
press play
up rec
wait 2s
expect ui tape.transport == rec
expect screen golden/tape-stereo-recording.png
press stop
press stop
up c4
expect ui tape.takes == 1
press t2                          # track 2 alone: chosen, the pair still linked
expect ui tape.track == 2
expect ui tape.takes == 1         # the same take on both

down shift                        # with shift: 7-8 too
down t3
press t4
up t3
up shift
expect ui tape.stereo == 1-2 7-8
wait 1500ms                       # the pop-up gone
expect screen golden/tape-stereo.png

press mixer                       # the core knows: the mixer pans them
expect ui bar.crumbs == master / mixer
expect ui mixer.stereo == 9
expect ui mixer.pan.1 == l50
expect ui mixer.pan.2 == r50
expect ui mixer.pan.3 == c
turn enc4 -9                      # orange: both levels
expect ui mixer.level.1 == 90
expect ui mixer.level.2 == 90
expect ui mixer.level.3 == 99
press s2                          # from track 2: the same pair
turn enc3 10                      # white: the pair's balance
expect ui mixer.balance.1 == r10
expect ui mixer.balance.2 == r10
expect screen golden/mixer-stereo.png

press tape                        # unlinked: the other way round works too
down t2
press t1
up t2
expect ui tape.stereo == 7-8
expect ui tape.popup == mono
press mixer
expect ui mixer.stereo == 8
expect ui mixer.pan.1 == r10      # the pair's balance stays as track 1's pan
expect ui mixer.pan.2 == c
