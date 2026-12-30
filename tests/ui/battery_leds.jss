# The LED strip as the battery (E483; the owner, 2026-12-29): in standby and under the screensaver, while plugged in. A
# LED for each fifth: charging, they fill from the bottom one up to it, hold, go dark and start again; full, all five
# stand still. A step is 350 ms.

boot seed tests                             # the core's test modules (tests/modules)
battery 47 charging
usb power
wait 1100ms
expect leds meter                           # the screen in use: the level meter
switch off                                  # standby
wait 300ms
expect ui standby == power switch off
expect leds 3      # 40 to 60 %: three
wait 1050ms
expect leds 0
wait 350ms
expect leds 1
wait 350ms
expect leds 2
wait 350ms
expect leds 3
wait 350ms
expect leds 3
wait 350ms
expect leds 3
wait 350ms
expect leds 3      # held
wait 350ms
expect leds 0

# not charging (full): still. Each fifth's ends
battery 100
wait 1100ms
expect leds 5
wait 350ms
expect leds 5
battery 100 charging                        # still topping up: full all the same
wait 1100ms
expect leds 5
wait 350ms
expect leds 5
wait 350ms
expect leds 5
battery 99 charging
wait 1100ms
expect leds 5
wait 1050ms
expect leds 2                               # filling again
battery 80
wait 1100ms
expect leds 5
battery 79
wait 1100ms
expect leds 4
battery 20
wait 1100ms
expect leds 2
battery 19
wait 1100ms
expect leds 1
battery 0
wait 1100ms
expect leds 1
usb off                                     # the cable out: dark (on the unit the power goes with it)
wait 1100ms
expect leds meter
switch on
usb power
battery 100
wait 1100ms
expect leds meter

# the screensaver: the same; a key gives the strip back to the meter
down shift
press help
up shift
turn enc3 -4                                # 10 min -> 30 s
press synth
wait 31s
expect ui screensaver == JimOS
expect leds 5
press synth
expect leds meter
