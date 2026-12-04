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
