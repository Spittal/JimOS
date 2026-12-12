# The follower (E356): a modulator moving its target by how loud a source is, read from the levels service. Its page is
# the UI kit's blocks under the last 2.2 s scrolling right to left: the source's level as faded blue columns, the
# envelope as a green line, on a 48 dB scale. Blue picks the source (the live sound, then the tape's tracks), green
# the amount; shift: attack, release, gain. A tape's track as the source: follower_track.jss.
down synth                                  # the OS starts on tape: this session's synth page
up synth
down shift
press t4                                    # the synth's modulators
up shift
press enc4
press enc4                                  # the first row: the follower
expect ui bar.crumbs == synth / 1/1 follower
expect ui blocks == main
expect ui block.enc1.label == source
expect ui block.enc1 == live
expect ui block.enc2.label == amount
expect ui block.enc2 == +49%
expect ui block.enc3 == none                # nothing moved yet
turn enc4 1                                 # orange: a target, the test synth (tone), and its parameters
turn enc4 1
expect ui block.enc3 == tone
expect ui block.enc4 == shape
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

down help
expect ui help == synth / follower
up help
