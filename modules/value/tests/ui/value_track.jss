# Value on a tape's track (the follower's, E356): its source is one of the multitrack's tracks, read from the levels
# service.
# The set is built here: value alone, then the test tape whose track 1 hums while it runs (test.reel.hum), the
# test mixer (the levels of a tape's tracks are measured while a mixer mixes them) and the test synth as the target.
# Run: jimos module test modules/value. Golden: golden/value-track.png.
boot seed none
module load build:jmod/test/test.reel.hum.jmod
module load build:jmod/test/test.desk.jmod
module load build:jmod/test/test.tone.jmod
wait 300ms
down synth
up synth
down shift
press t4                                    # the synth's modulators
up shift
press enc4
press enc4                                  # value
expect ui bar.crumbs == synth / 1/1 value
turn enc4 1                                 # its target: the test synth's shape
turn enc4 1
expect ui block.enc3 == tone
expect ui block.enc4 == shape

down shift
press t4                                    # the modulators: value, aimed at the test synth's shape
up shift
expect ui list.selected == value
expect ui list.value == shape
press enc4
expect ui bar.crumbs == synth / 1/1 value
turn enc1 12                                # blue: past the fixed sources, track 1
expect ui block.enc1 == track 1
turn enc1 20                                # no further than the tape's last track
expect ui block.enc1 == track 4
turn enc1 -3                                # back to track 1
expect ui block.enc1 == track 1
expect ui value.source == 0               # the tape at rest
press play                                  # the tape runs: track 1 hums
wait 1100ms
expect ui value.source != 0
expect screen golden/value-track.png
press stop
press stop

