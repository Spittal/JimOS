# Part 2 (tests/live/run.sh): started again on the same store, the setup is as it was left.
wait 1s
expect log setup restored
press synth
press t4
expect ui bar.crumbs == synth / 1/1 lfo
press s1             # sound 1 has none
press t4
expect ui bar.crumbs == synth / no modulators
press seq            # in synth mode the key turns the sequencer, restored on, off (as stock)
expect ui bar.crumbs == sequencer / off
press seq            # and on again: its pattern as it was left
expect ui bar.crumbs == sequencer / endless
expect ui endless.steps == 2/128
press synth
press s2             # where it came from, kept
expect ui bar.crumbs == synth / 2 sub: bass
press tape
expect ui tape.speed == +3 st
press mixer
expect ui bar.crumbs == master / mixer
expect ui mixer.level.1 == 79
press mixer                       # again: the master's effects
expect ui bar.crumbs == master / 1/1 eq
