# The battery in the header (E67, E70): the percent, "+" while charging; it follows the platform's reading within
# a second, without any input.

expect no ui header.battery     # the simulator has no battery
battery 94
wait 1100ms
expect ui header.battery == 94%
battery 95 charging
wait 1100ms
expect ui header.battery == 95%+
expect screen golden/battery-charging.png
battery 95
wait 1100ms
expect ui header.battery == 95%
