# The module ABI's controls (M4.2): a shift layer of parameters and encoder taps, through the probe module.

module probe
down shift                       # the probe draws its own screen: force the standard one (settings)
press help
up shift
turn enc4 1                      # orange scrolls the list
turn enc3 1                      # white: force simple synth view on
press synth                      # a mode key leaves settings
expect ui label.enc1 == level
expect ui label.enc2 == two
down shift                       # the shift layer while held
expect ui label.enc1 == fine1
expect ui encoder.enc1 == 0
turn enc1 7
expect ui encoder.enc1 == 7      # the shift parameter moved
expect screen golden/controls-shift.png
up shift
expect ui label.enc1 == level
expect ui encoder.enc1 == 50     # the plain parameter didn't
expect audio silent
press enc1                       # a tap: "on"
wait 200ms
expect audio active
expect log tap on
down shift
press enc1                       # shift + tap: "off"
up shift
wait 200ms
expect audio silent
expect log tap off
# Fine adjust (the owner, 2026-12-09): an encoder with no click of its own, held down while it turns, moves a tenth
# of a step, its value shown with the tenth; one with a click (the probe's blue tap) keeps whole steps
expect ui encoder.enc2 == 0
down enc2
turn enc2 3
expect ui encoder.enc2 == 0.3
turn enc2 -1
expect ui encoder.enc2 == 0.2
up enc2
expect ui encoder.enc2 == 0     # the tenth is shown while held
turn enc2 1
expect ui encoder.enc2 == 1     # whole steps again
down enc2
expect ui encoder.enc2 == 1.2
up enc2
down shift
down enc1                        # shift's blue has a tap ("off"): no fine turn
turn enc1 2
expect ui encoder.enc1 == 9
up enc1
up shift
module gears
# Gears draws its own screen (E157); the rest reads the synth page's encoder bars: the simple view (settings)
down shift
press help
up shift
turn enc4 1                                 # force simple synth view
turn enc3 1                                 # on
press synth
expect ui label.enc1 == shape
down shift                       # gears' shift layer: the sub on blue (the probe's layer is above)
expect ui label.enc1 == sub
up shift
