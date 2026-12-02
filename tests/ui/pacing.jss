# Frame pacing (E89): drawing gets at most a quarter of the main loop. When a present takes long (on the unit, a
# heavy audio load preempting it), the frame clock slows, at most to 10 a second; when drawing is cheap again, it
# runs at 30 again.

press tape
press play                  # the tape rolls: its screen animates, a frame every 33 ms
wait 200ms
draw-cost 20000             # each present now claims 20 ms: frames every 80 ms
wait 200ms
expect log frames slowed: drawing took 20000 us
draw-cost 0
wait 300ms
expect log frames at full rate: drawing took 0 us
press stop
