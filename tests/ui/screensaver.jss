# The screensaver (E47, E68): the screen timeout without input (10 min at start; 30 s here, set in settings), then
# black but for the JimOS logo bouncing around the safe area, changing colour at each bounce; the first input only
# wakes the screen.

boot seed tests                             # the core's test modules (tests/modules)
down shift
press help
up shift
turn enc3 -4                # 10 min -> 30 s
expect ui list.value == 30 s
press synth                 # a mode key leaves settings
wait 29s
expect ui bar.mode == synth
expect no ui screensaver
wait 2s
expect ui screensaver == JimOS
expect no ui bar.mode
expect log screensaver on
expect visible
expect screen golden/screensaver.png
wait 2s                     # it moved: 50 steps
expect screen golden/screensaver-2s.png
wait 60s                    # many bounces, and never under the bezel
expect ui screensaver == JimOS
expect visible
press drum                  # wakes the screen, and nothing else
expect ui bar.mode == synth
expect log screensaver off
press drum
expect ui bar.mode == drum
turn enc1 5
wait 29s
expect no ui screensaver    # each input restarts the 30 s
