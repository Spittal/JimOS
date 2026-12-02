# The slot graph's effects (ADR 0008, E99): in synth, drum and master modes T1 is the source, T3 the effects page.
# T3 again steps to the next effect, then to "+" (the browser), then round; on the browser blue chooses and a blue press
# adds after the last; shift + T3 adds after the effect shown; lift removes it. Run: jimos test. Goldens: golden/effects-*.png, looked at first.

# Synth: no effects yet, so T3 opens the browser
press t3
expect ui bar.crumbs == synth / add effect
expect ui list.rows == 2
expect ui row.0 == drive
expect ui row.1 == eq
down help
expect ui help == add effect
up help

# Add the drive (the browser's first row)
press enc1
expect ui bar.crumbs == synth / 1/1 drive
expect log added drive
expect ui label.enc1 == drive              # the drive's own parameters on the encoders
expect ui encoder.enc1 == 40              # its drive starts at 40
turn enc1 10
expect ui encoder.enc1 == 50
down c4
wait 200
expect audio active
up c4

# T3: on to "+", then the EQ added after the drive
press t3
expect ui bar.crumbs == synth / add effect
turn enc1 1
expect ui list.selected == eq
press enc1
expect ui bar.crumbs == synth / 2/2 eq
expect screen golden/effects-synth-eq.png

# T3 goes round ("+", then the first): the drive again, its value kept
press t3
expect ui bar.crumbs == synth / add effect
press t3
expect ui bar.crumbs == synth / 1/2 drive
expect ui encoder.enc1 == 50

# T1: back to the synth's own controls; T3 returns to the effect last shown
press t1
expect ui bar.crumbs == synth / sub
press t3
expect ui bar.crumbs == synth / 1/2 drive

# Shift + T3: add after the effect shown, here a second drive between the first and the EQ
down shift
press t3
up shift
expect ui bar.crumbs == synth / add effect
expect ui list.selected == drive           # the browser opens on its first row
press enc1
expect ui bar.crumbs == synth / 2/3 drive
expect ui encoder.enc1 == 40               # a new drive starts at its own values

# Lift removes the effect shown
press lift
expect ui bar.crumbs == synth / 2/2 eq
press lift
press lift
expect ui bar.crumbs == synth / add effect  # all gone: the browser again
down c4
wait 200
expect audio active
up c4

# Drum mode has its own chain
press drum
press t3
expect ui bar.crumbs == drum / add effect
press enc1
expect ui bar.crumbs == drum / 1/1 drive

# The master: the mixer key shows its effects
press mixer
expect ui bar.mode == master
expect ui bar.crumbs == master / add effect
turn enc1 1
press enc1
expect ui bar.crumbs == master / 1/1 eq
press synth
down c4
wait 200
expect audio active                        # synth through the master's EQ
up c4
expect screen golden/effects-synth-page.png
expect visible
