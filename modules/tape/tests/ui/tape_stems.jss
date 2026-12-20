# Issue #78 (the owner, 2026-12-18): settings -> tape -> "bounce stems": a white press renders each track whole, from
# the tape's start, into a WAV in the tape's folder (data/org.jimos.tape/track1.wav ... track8.wav), seen in disk mode;
# an empty track gets none. The tape as it was when turned: what is played meanwhile doesn't change it.

press tape
wait 1s                           # the tape's table is read from the storage first (E303)
down c4                           # a take on track 1, 0:00-0:02
down rec
press play
up rec
wait 2s
press stop
press stop
up c4
press t3                          # and one on track 3
down stop
press left                        # stop + left: the tape's start
up stop
down e4
down rec
press play
up rec
wait 1s
press stop
press stop
up e4
expect ui tape.takes == 1

down shift                        # settings, the tape's row, into its settings
press help
up shift
turn enc4 5
expect ui left.selected == tape
press enc4
turn enc4 2
expect ui right.selected == bounce stems: ready
expect ui right.press == bounce stems: ready
turn enc3 1                       # a turn is no action: nothing happens
expect ui right.selected == bounce stems: ready
press enc3                        # white pressed: go; the page follows it, a track at a time, loading (the kit's spinner)
wait 50ms
expect ui right.busy == bounce stems: track 1
wait 6s
expect ui right.selected == bounce stems: done
expect no ui right.busy
expect store data/org.jimos.tape/track1.wav riff
expect store data/org.jimos.tape/track3.wav riff
expect no store data/org.jimos.tape/track2.wav
expect no store data/org.jimos.tape/track8.wav
