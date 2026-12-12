boot seed bundled   # TODO: among the bundled set still
# volume, a utility effect (E345): gain (blue: -inf, -60 dB to +12 dB), balance (green), stereo width (white: 0 %
# mono, 100 % as it came, 200 % the side doubled), and on shift + orange the polarity (off, left, right, both). Its
# page is the UI kit's blocks under a picture: the stage, the stereo image on it in white as wide as the width, a green
# ring where the balance stands, and a bar a channel on the image's ends, blue (orange when flipped): the gain faded
# behind, the sound's level bright in front. Run: jimos test. Goldens: golden/volume-*.png, looked at before committing.

down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
down shift
press t3
up shift
press enc4                                  # into the effects to add
turn enc4 10                                # drive, eq, delay, reverb, opto, filter, fwfft, moon, chef, halo, volume
expect ui right.selected == volume
press enc4                                  # add it: its page
expect ui bar.crumbs == synth / 1/1 volume
expect log added volume
expect ui blocks == main
expect ui block.enc1.label == gain
expect ui block.enc1 == 0db
expect ui block.enc2.label == balance
expect ui block.enc2 == centre
expect ui block.enc3.label == width
expect ui block.enc3 == 100%
expect ui volume.left == silent             # no sound: the bars only their gain, faded
expect ui volume.right == silent
expect screen golden/volume-still.png
expect visible

# A chord: both bars rise with the sound
down c4
down e4
down g4
wait 1s
expect audio active
expect ui volume.left != silent
expect ui volume.right != silent
expect screen golden/volume-sound.png

# Gain to the top, the balance to the left, the width to mono: the bars side by side, the right one lower
turn enc1 24
expect ui block.enc1 == +12db
turn enc2 -30
expect ui block.enc2 == left 60
turn enc3 -50
expect ui block.enc3 == mono
wait 1s
expect screen golden/volume-mono.png

# Wide, the left channel's polarity flipped (shift + orange): its bar orange
turn enc3 100
expect ui block.enc3 == 200%
down shift
expect ui blocks == shift
expect ui block.shift.enc4.label == invert
turn enc4 1
expect ui block.shift.enc4 == left
up shift
wait 500ms
expect screen golden/volume-flipped.png

# Down to -inf: silence out, the bars fall
turn enc1 -100
expect ui block.enc1 == -inf
wait 1s
expect ui volume.left == silent
expect ui volume.right == silent
up c4
up e4
up g4

down help
expect ui help == synth / volume
expect ui hint.0 == blue turn: gain
expect ui hint.1 == green turn: balance
expect ui hint.2 == white turn: width
expect ui hint.3 == white click: on, off
expect ui hint.4 == shift+orange turn: invert
up help
