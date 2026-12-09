# Rec held, then a key (the owner, 2026-12-04): the tape starts recording with that note, from any page, and carries
# on after both are let go, until stop.

down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
expect ui bar.crumbs == synth / gears
down rec
down c4                             # the synth plays it; the tape records from here
up rec
wait 500ms
up c4
wait 1s
press tape
expect ui tape.transport == rec     # still recording, nothing held
down rec
press e4                            # another key while recording: the same take goes on
up rec
press stop
wait 2s
expect ui tape.transport == stop
expect ui tape.takes == 1
