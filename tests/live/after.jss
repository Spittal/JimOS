# Part 2 (tests/live/run.sh): started again on the same store, the setup is as it was left.
wait 1s
expect log setup restored
press synth
press t4
expect ui bar.crumbs == synth / 1/1 ramp
press s1             # sound 1 has none
press t4
expect ui bar.crumbs == synth / no modulators
press seq            # restored on: from another page the key opens its page
expect ui bar.crumbs == sequencer / octave
press seq            # on its page: off
expect ui bar.crumbs == sequencer / off
press seq            # and on again: its setting as it was left
expect ui bar.crumbs == sequencer / octave
expect ui block.enc1 == 11 st
press synth
press s2             # where it came from, kept
expect ui bar.crumbs == synth / 2 tone: sharp
press tape
expect ui encoder.enc1 == 53
press mixer
expect ui bar.crumbs == master / desk
expect ui encoder.enc1 == 80
press t3
expect ui bar.crumbs == master / 1/1 gain 2
press tempo          # the tempo and the groove as they were left
expect ui encoder.enc1 == 126.0
expect ui encoder.enc4 == 30
