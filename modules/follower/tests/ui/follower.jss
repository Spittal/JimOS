boot seed bundled   # TODO: among the bundled set still
# The follower (E356): a modulator moving its target by how loud a source is, read from the levels service. Its page is
# the UI kit's blocks under the last 2.2 s scrolling right to left: the source's level as faded blue columns, the
# envelope as a green line, on a 48 dB scale. Blue picks the source (the live sound, then the tape's tracks), green
# the amount; shift: attack, release, gain.
down synth                                  # the OS starts on tape: this session's synth page
up synth
down shift
press t4                                    # the synth's modulators
up shift
press enc4
turn enc4 1                                 # the second: the follower
press enc4
expect ui bar.crumbs == synth / 1/1 follower
expect ui blocks == main
expect ui block.enc1.label == source
expect ui block.enc1 == live
expect ui block.enc2.label == amount
expect ui block.enc2 == +49%
expect ui block.enc3 == none                # nothing moved yet
turn enc4 1                                 # orange: a target, gears, and its parameters
turn enc4 1
expect ui block.enc3 == gears
expect ui block.enc4 == cutoff
expect ui follower.level == 0               # silence: nothing to follow
expect ui follower.envelope == 0

# The live sound: a note held, then let go; the envelope rises with it and falls in the release's time
down c4
wait 600ms
expect ui follower.level != 0
expect ui follower.envelope != 0
up c4
wait 400ms
expect screen golden/follower-live.png
wait 3s
expect ui follower.envelope == 0            # the note's tail gone, the envelope with it

# Shift: attack, release and gain
down shift
expect ui blocks == shift
expect ui block.shift.enc1.label == attack
expect ui block.shift.enc1 == 7.4ms
expect ui block.shift.enc2.label == release
expect ui block.shift.enc2 == 120ms
expect ui block.shift.enc3.label == gain
expect ui block.shift.enc3 == +0db
turn enc2 30                                # a longer release
expect ui block.shift.enc2 == 775ms
turn enc3 25                                # +6 dB
expect ui block.shift.enc3 == +6db
up shift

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
press t4                                    # the modulators: the follower, aimed at gears' cutoff
up shift
expect ui list.selected == follower
expect ui list.value == cutoff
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

down help
expect ui help == synth / follower
up help
