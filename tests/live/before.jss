# The setup kept across restarts (the owner, 2026-12-04), part 1 of 2 (tests/live/run.sh), on the core's test
# modules: sound 3 with a modulator, and the sequencer on with a setting changed; saved once it has settled.
press seq
expect ui bar.crumbs == sequencer / octave
turn enc1 -5
expect ui block.enc1 == 11 st
press synth
press s3
down shift
press t4
up shift
press enc4
press enc4
expect ui bar.crumbs == synth / 1/1 ramp
# sound 2 from another preset (the browser keeps where it came from)
press s2
down shift
press s2
up shift
turn enc4 1
press enc4
expect ui bar.crumbs == synth / 2 tone: sharp
press s3
# the multitrack: a setting of its own
press tape
turn enc1 3
expect ui encoder.enc1 == 53
# the master: an effect
press mixer
press t3
down shift
press t3
up shift
press enc4
turn enc4 1
press enc4
expect ui bar.crumbs == master / 1/1 gain 2
# the mixer: its level down
press t1
expect ui bar.crumbs == master / desk
turn enc1 -20
expect ui encoder.enc1 == 80
# the clock (issue #87): the tempo and the groove, the transport's, kept by the core whatever fills the place
press tempo
expect ui encoder.enc1 == 120.0
turn enc1 6
expect ui encoder.enc1 == 126.0
turn enc4 3
expect ui encoder.enc4 == 30
wait 10s
expect log setup saved
