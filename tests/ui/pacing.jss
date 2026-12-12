# Frame pacing (E89, E170): drawing may take the whole main loop between audio's interrupts, no more. When a present
# takes longer than a frame (on the unit, heavy art or a heavy audio load preempting it), the frame clock slows to
# what it took, at most to 10 a second; when drawing is cheap again, it runs at 30 again.

boot seed tests                             # the core's test modules (tests/modules)
press tape
press play                  # the tape rolls: its screen animates, a frame every 33 ms
wait 200ms
draw-cost 50000             # each present now claims 50 ms: frames every 50 ms
wait 300ms
expect log frames slowed: drawing took 50000 us
draw-cost 0
wait 300ms
expect log frames at full rate: drawing took 0 us
press stop
