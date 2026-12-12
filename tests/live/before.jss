# The setup kept across restarts (the owner, 2026-12-04), part 1 of 2 (tests/live/run.sh): sound 3 with an lfo, and
# endless with two steps; saved once it has settled.
press seq
expect ui bar.crumbs == sequencer / endless
down shift
press c4
press d4
up shift
expect ui endless.steps == 2/128
press synth
press s3
down shift
press t4
up shift
press enc4
press enc4
expect ui bar.crumbs == synth / 1/1 lfo
# sound 2 from a preset: bricks' tower (gears has none while prototyped) (the browser keeps where it came from)
press s2
down shift
press t1
up shift
press enc4
turn enc4 1
press enc4
expect ui bar.crumbs == synth / 2 bricks: tower
press s3
# the tape: three semitones up
press tape
turn enc3 3
expect ui tape.speed == +3 st
# the master: an eq
press mixer
press t3
down shift
press t3
up shift
press enc4
turn enc4 1
press enc4
expect ui bar.crumbs == master / 1/1 eq
# the mixer: track 1 down
press t1
expect ui bar.crumbs == master / mixer
turn enc4 -20                # orange: its level (E350)
expect ui mixer.level.1 == 79
wait 10s
expect log setup saved
