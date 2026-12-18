# A master modulator's link into a channel's place (issue #91): when the channel's sound changes and the place
# empties, the link is kept and shown as missing (no route meanwhile); a sound with a module in that place takes it
# again. Run: jimos test.

# Sound 1 on the synth: an effect in place 1
boot seed tests                             # the core's test modules (tests/modules)
press synth
down shift
press t3
up shift
press enc4
press enc4
expect ui bar.crumbs == synth / 1/1 gain

# The master's ramp, aimed at it: white picks the place (the synth's source, then its effect), orange its parameter
press mixer
down shift
press t4
up shift
press enc4
press enc4
expect ui bar.crumbs == master / 1/1 ramp
turn enc3 1
expect ui encoder.enc3 == gain
down shift
press t4
up shift
expect ui list.value != missing
expect ui list.value != no target

# Sound 2 on the synth: no effects. The link stays, missing
press synth
press s2
press mixer
press t4
expect ui encoder.enc3 == missing
down shift
press t4
up shift
expect ui list.value == missing

# Back to sound 1: its effect in place 1 again, and the link with it
press synth
press s1
press mixer
press t4
expect ui encoder.enc3 == gain
down shift
press t4
up shift
expect ui list.value != missing
