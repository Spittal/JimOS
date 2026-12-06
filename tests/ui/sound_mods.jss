# Sounds keep their modulators (the owner, 2026-12-04): each sound 1-8 has its own, with their targets and the
# player's off; a synth preset saved with them loads them back. Effects keep their off too.

# Sound 1: an lfo on gears' cutoff, turned off
press synth
down shift
press t4
up shift
press enc4
press enc4
expect ui bar.crumbs == synth / 1/1 lfo
turn enc4 2          # its target: gears' cutoff
press enc3           # white's click: off
expect ui bar.crumbs == synth / 1/1 lfo off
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
expect ui bar.crumbs == synth / 1/1 drive off

# Sound 2: none of them
press s2
press t4
expect ui bar.crumbs == synth / no modulators

# Back to sound 1: the lfo, its target and its off
press s1
press t4
expect ui bar.crumbs == synth / 1/1 lfo off
press enc3           # on again: its target shows
down shift
press t4
up shift
expect ui list.value == cutoff
press t3
expect ui bar.crumbs == synth / 1/1 drive off
