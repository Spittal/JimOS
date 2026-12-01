# The screen blanker (E47): 30 s without input, then black but for a dim dot that moves every 2 s; the first
# input only wakes the screen.

wait 29s
expect ui header.mode == synth
expect no ui sleep
wait 2s
expect ui sleep == asleep
expect no ui header.mode
expect log screen asleep
expect screen golden/sleep.png
wait 2100ms                 # the dot moves
expect ui sleep == asleep
press drum                  # wakes the screen, and nothing else
expect ui header.mode == synth
expect log screen awake
press drum
expect ui header.mode == drum
turn enc1 5
wait 29s
expect no ui sleep          # each input restarts the 30 s
