# The battery in the bottom bar (E67, E70, E483): the percent, then a bolt while the unit is plugged in: still, or
# filling again and again while the battery charges. It follows the platform's reading within a second, without any
# input.

boot seed tests                             # the core's test modules (tests/modules)
down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
expect no ui bar.battery     # the simulator has no battery
battery 94
wait 1100ms
expect ui bar.battery == 94%
expect no ui bar.power                      # on the battery: no bolt
battery 95 charging
wait 1100ms
expect ui bar.battery == 95%
expect ui bar.power == charging
expect screen golden/battery-charging.png
wait 480ms                                  # three steps on, nothing touched: the bolt fuller
expect screen golden/battery-charging-later.png
battery 95                                  # full, the cable in: the bolt stands still
usb power
wait 2200ms
expect ui bar.battery == 95%
expect ui bar.power == plugged in
expect screen golden/battery-plugged.png
wait 480ms
expect screen golden/battery-plugged.png
expect leds meter                           # the screen in use: the strip is the level meter
usb off
wait 1100ms
expect no ui bar.power
