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
wait 10s
expect log setup saved
