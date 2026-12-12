# The battery in the header (E67, E70): the percent, "+" while charging; it follows the platform's reading within
# a second, without any input.

boot seed tests                             # the core's test modules (tests/modules)
down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
expect no ui bar.battery     # the simulator has no battery
battery 94
wait 1100ms
expect ui bar.battery == 94%
battery 95 charging
wait 1100ms
expect ui bar.battery == 95%+
expect screen golden/battery-charging.png
battery 95
wait 1100ms
expect ui bar.battery == 95%
