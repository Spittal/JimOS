# Value (from the follower, E356): a modulator moving its target by a value from the unit. Its page is the UI kit's
# blocks under the last 2.2 s scrolling right to left: the source as faded blue columns, what it moves as a green line.
# Blue picks the source (the live sound, the master, the envelope, the notes, the tilt, the volume, MIDI, then the
# tape's tracks), green the amount; shift: attack, release, gain, or for the envelope attack, decay, sustain, release.
# A tape's track as the source: value_track.jss.
down synth                                  # the OS starts on tape: this session's synth page
up synth
down shift
press t4                                    # the synth's modulators
up shift
press enc4
press enc4                                  # the first row: value
expect ui bar.crumbs == synth / 1/1 value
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
expect ui value.source == 0               # silence: nothing to follow
expect ui value.now == 0

# The live sound: a note held, then let go; the envelope rises with it and falls in the release's time
down c4
wait 600ms
expect ui value.source != 0
expect ui value.now != 0
up c4
wait 400ms
expect screen golden/value-live.png
wait 3s
expect ui value.now == 0            # the note's tail gone, the envelope with it

# Shift: attack, release and gain
down shift
expect ui blocks == shift
expect ui block.shift.enc1.label == attack
expect ui block.shift.enc1 == 7.4ms
expect ui block.shift.enc2.label == release
expect ui block.shift.enc2 == 120ms
expect ui block.shift.enc3.label == gain
expect ui block.shift.enc3 == +0db
turn enc2 30                                # a longer release (endless: a hundredth a detent)
expect ui block.shift.enc2 == 776ms
turn enc3 25                                # +6 dB
expect ui block.shift.enc3 == +6db
up shift

down help
expect ui help == synth / value
up help

# The envelope: the shift page's names change, and a note plays it
turn enc1 2
expect ui block.enc1 == envelope
down shift
expect ui block.shift.enc1.label == attack
expect ui block.shift.enc2.label == decay
expect ui block.shift.enc3.label == sustain
expect ui block.shift.enc3 == 50%
expect ui block.shift.enc4.label == release
up shift
expect ui value.now == 0
down c4
wait 500ms
expect ui value.now != 0                    # held: at the sustain
up c4
wait 150ms
expect screen golden/value-envelope.png
wait 4s                                     # the release: 776 ms, turned above
expect ui value.now == 0                    # released

# The tilt: signed, around a middle line
turn enc1 3
expect ui block.enc1 == tilt x
tilt 0 0 1000
wait 4s
expect ui value.now == 0
tilt 250 0 950
wait 600ms
tilt -250 0 950
wait 600ms
expect ui value.now != 0
expect screen golden/value-tilt.png
