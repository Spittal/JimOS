# The tape's speed and the tempo (the owner, 2026-12-04; ADR 0012): the tape asks the transport for a rate, and the
# clock runs at the tempo set times it, so the click and the sequencers keep to the tape's bars; the tempo set stays
# as it was. The OP-1's rule: a tempo set afterwards is a new grid, and the tape's speed goes back to 0 (the state's
# rate back to 1); nobody sends the tape a message, it reads the rate back. The clock here is the test one (tick: its
# page shows the tempo set, blue asks for another). The tempo heard beside the one set is the clock module's to show
# (modules/metronome). Run: jimos module test tape.
press tape
turn enc3 12                      # white: +12 semitones, twice as fast
wait 100ms
expect ui tape.speed == +12 st
press tempo
wait 100ms
expect ui bar.crumbs == tempo / tick
expect ui block.enc1 == 120.0     # the tempo set: untouched by the tape's speed
press tape
turn enc3 -5                      # a fifth up
wait 100ms
expect ui tape.speed == +7 st
press tempo
wait 100ms
turn enc1 10                      # blue: a tempo set, 130: a new grid
wait 100ms
expect ui block.enc1 == 130.0
press tape
wait 100ms
expect ui tape.speed == 0 st      # the rate back to 1, read back by the tape
# Play and stop are the transport's, on any page: the tape runs with it
press tempo
press play
wait 100ms
press tape
expect ui tape.transport == play
press tempo
press stop
press stop
wait 100ms
press tape
expect ui tape.transport == stop
