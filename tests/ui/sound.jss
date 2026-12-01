# The core's sound (E48): the keyboard plays the sub engine; silence when nothing is held.

wait 200ms
expect audio silent
down c4
wait 300ms
expect audio active
up c4
wait 2s                     # the release dies away
expect audio silent
down right                  # an octave up
expect ui status == octave 1
up right
down a4
wait 100ms
expect audio active
up a4
