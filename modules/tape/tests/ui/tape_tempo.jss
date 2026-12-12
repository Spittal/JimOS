boot seed bundled   # TODO: among the bundled set still
# The tape's speed moves the tempo (the owner, 2026-12-04): the clock runs at the metronome's tempo times the tape's
# speed, so the click and the sequencers keep to the tape's bars; the tempo page shows the tempo heard and, beside
# it, the one set.

press tape
turn enc3 12                      # white: +12 semitones, twice as fast
wait 100ms
expect ui tape.speed == +12 st
press tempo
wait 100ms
expect ui metronome.bpm == 240.0
expect ui metronome.set == set 120.0
press tape
turn enc3 -24                     # an octave down: half as fast
wait 100ms
press tempo
wait 100ms
expect ui metronome.bpm == 60.0
press tape
turn enc3 12                      # back: as set
wait 100ms
press tempo
wait 100ms
expect ui metronome.bpm == 120.0
expect no ui metronome.set

# The OP-1's rule (the owner, 2026-12-04; ADR 0012): a tempo set afterwards is a new grid and the tape's speed goes
# back to 0 (the state's rate back to 1); nobody sends the tape a message, it reads the rate back.
press tape
turn enc3 7                       # a fifth up: heard at 179.8
wait 100ms
press tempo
wait 100ms
expect ui metronome.set == set 120.0
turn enc1 10                      # blue: the tempo, 130
wait 100ms
expect ui metronome.bpm == 130.0
expect no ui metronome.set
press tape
wait 100ms
expect ui tape.speed == 0 st

# Play and stop are the transport's, on any page: the click runs with it (the metronome no longer takes the keys)
press tempo
expect ui metronome.click == click: play
press play
wait 100ms
expect ui metronome.click == click on
press stop
wait 100ms
expect ui metronome.click == click: play
