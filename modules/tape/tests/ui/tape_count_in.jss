boot seed bundled   # TODO: among the bundled set still
# The tape's count-in (the owner, 2026-12-03: "Tape should have a count in mode"; the guide has none): a green click
# turns it on; record + play then counts a bar of the master tempo's beats, the tape still, the metronome clicking
# them from the clock's beat 1 (the clock put there at the press), and recording starts on the next bar's first beat.
# Already playing, record + play records at once: no count-in.

press tape
expect ui tape.count_in == off
press enc2                        # a green click: the count-in on
expect ui tape.count_in == on
down c4
down rec
press play
up rec
expect ui tape.transport == count
wait 1s
expect ui tape.transport == count
expect ui tape.time == 0:00.0     # the tape still while it counts
expect audio active               # the click (and the synth, heard live)
expect screen golden/tape-count-in.png
wait 1500ms                       # a bar at 120 BPM is 2 s, from the press (the clock put at beat 1)
expect ui tape.transport == rec
press stop
press stop
up c4
expect ui tape.takes == 1
press enc2
expect ui tape.count_in == off
