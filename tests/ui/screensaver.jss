# The screensaver (E47, E68): 30 s without input, then black but for the JimOS logo bouncing around the safe area,
# changing colour at each bounce; the first input only wakes the screen.

wait 29s
expect ui header.mode == synth
expect no ui screensaver
wait 2s
expect ui screensaver == JimOS
expect no ui header.mode
expect log screensaver on
expect visible
expect screen golden/screensaver.png
wait 2s                     # it moved: 50 steps
expect screen golden/screensaver-2s.png
wait 60s                    # many bounces, and never under the bezel
expect ui screensaver == JimOS
expect visible
press drum                  # wakes the screen, and nothing else
expect ui header.mode == synth
expect log screensaver off
press drum
expect ui header.mode == drum
turn enc1 5
wait 29s
expect no ui screensaver    # each input restarts the 30 s
