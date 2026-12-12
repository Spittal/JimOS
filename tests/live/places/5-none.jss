# Part 5 (tests/live/places/run.sh): every tape, mixer, recorder and clock removed before this start (the owner,
# 2026-12-12, of removing the only tape: "that's just how it works"). Each of those places is left empty, said in the
# log and on its page; no fault, every key on those pages is safe, and the rest of the instrument goes on.
wait 2s
expect log setup restored
expect log none installed for the tape: left empty
expect log none installed for the mixer: left empty
expect log none installed for the album: left empty
expect log none installed for the clock: left empty
expect no log stopped
press tape
expect ui empty == no tape installed
press rec
press play
press stop
turn enc1 3
turn enc4 -3
press enc2
down shift
press tape
up shift
expect ui empty == no multitracks installed
press mixer
press t1
turn enc3 5
down shift
press t1
up shift
expect ui empty == no mixers installed
press tempo
turn enc1 5
down shift
press usb
up shift
expect ui empty == no recorders installed
# the synth still plays
press synth
down c4
wait 300ms
expect audio active
up c4
wait 8s
expect log setup saved
expect no log stopped
