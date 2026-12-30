# The battery utility (E483): what the power service says, drawn, in each state. `battery` is the percent and whether it
# charges, `gauge` the charge, the capacity (mAh) and the current (mA), `usb` the cable.

wait 800ms
down shift
press help
up shift
turn enc4 4
press enc4
expect ui list.selected == battery          # the only utility here
press enc4
wait 400ms
expect ui bar.crumbs == utilities / battery
expect ui battery.percent == --             # nothing read yet
expect ui battery.charge == not known

battery 59 charging
gauge 1068 1800 153
usb computer
wait 1500ms
expect ui battery.percent == 59%
expect ui battery.state == charging
expect ui battery.charge == 1068 / 1800 mah
expect ui battery.current == +153 ma
expect ui battery.full_in == about 4 h 45 m
expect ui battery.cable == a computer
expect ui bar.power == charging
expect visible
expect screen golden/charging.png
wait 600ms                                  # the light climbs, the bolt fills
expect screen golden/charging-later.png

battery 100                                 # full, on a charger: still
gauge 1800 1800 0
usb power
wait 2200ms
expect ui battery.state == full
expect no ui battery.full_in
expect ui battery.cable == a charger
expect screen golden/full.png

battery 47                                  # the cable out
gauge 850 1800 -182
usb off
wait 1100ms
expect ui battery.state == on battery
expect ui battery.lasts == about 4 h 40 m
expect ui battery.cable == none
expect no ui bar.power
expect screen golden/on-battery.png

battery 8
gauge 140 1800 -182
wait 1100ms
expect ui battery.state == low: charge me
expect screen golden/low.png

press enc1                                  # a blue click goes back
expect ui bar.crumbs == settings / utilities
