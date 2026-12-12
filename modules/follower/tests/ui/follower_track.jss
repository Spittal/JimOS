# The follower on a tape's track (E356): its source is one of the multitrack's tracks, read from the levels service.
# This session is about the follower working with JimOS's tape (org.jimos.tape: a multitrack that records, where the
# test tape's tracks are silent), so it builds its own set: the follower alone, then the tape, and the test modules
# for the rest. It fails if the tape changes how a track is recorded or how many tracks it has.
boot seed none
module load build:jmod/org.jimos.tape.jmod
module load build:jmod/test/test.desk.jmod
module load build:jmod/test/test.tone.jmod
wait 300ms
down synth
up synth
down shift
press t4                                    # the synth's modulators
up shift
press enc4
press enc4                                  # the follower
expect ui bar.crumbs == synth / 1/1 follower
turn enc4 1                                 # its target: the test synth's shape
turn enc4 1
expect ui block.enc3 == tone
expect ui block.enc4 == shape

# A tape track: two notes recorded on track 1, played back with nothing played live; the follower on track 1
press tape
wait 1s                                     # the tape's table is read from the storage first (E303)
down rec
press play                                  # record + play: recording on track 1
up rec
down c4
wait 300ms
up c4
wait 500ms
down g4
wait 300ms
up g4
wait 600ms
press stop
press stop                                  # at rest at once
down stop
press left                                  # stop + left: the start
up stop
press synth
down shift
press t4                                    # the modulators: the follower, aimed at the test synth's shape
up shift
expect ui list.selected == follower
expect ui list.value == shape
press enc4
expect ui bar.crumbs == synth / 1/1 follower
turn enc1 1                                 # blue: track 1
expect ui block.enc1 == track 1
turn enc1 20                                # no further than the tape's last track
expect ui block.enc1 == track 8
turn enc1 -7
expect ui block.enc1 == track 1
expect ui follower.level == 0               # the tape at rest
press play                                  # the tape plays what was recorded
wait 1100ms
expect ui follower.level != 0
expect screen golden/follower-track.png
press stop
press stop

