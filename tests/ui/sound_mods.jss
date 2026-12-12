# Sounds keep their modulators (the owner, 2026-12-04): each sound 1-8 has its own, with their targets and the
# player's off; a synth preset saved with them loads them back. Effects keep their off too.

# Sound 1: a ramp on tone's level, turned off
boot seed tests                             # the core's test modules (tests/modules)
press synth
down shift
press t4
up shift
press enc4
press enc4
expect ui bar.crumbs == synth / 1/1 ramp
turn enc4 2          # its target: tone's level
press enc3           # white's click: off
expect ui bar.crumbs == synth / 1/1 ramp off
down shift
press t4
up shift
expect ui list.value == off

# and an effect, turned off
down shift
press t3
up shift
press enc4
press enc4
press enc3
expect ui bar.crumbs == synth / 1/1 gain off

# Sound 2: none of them
press s2
press t4
expect ui bar.crumbs == synth / no modulators

# Back to sound 1: the ramp, its target and its off
press s1
press t4
expect ui bar.crumbs == synth / 1/1 ramp off
press enc3           # on again: its target shows
down shift
press t4
up shift
expect ui list.value == level
press t3
expect ui bar.crumbs == synth / 1/1 gain off
