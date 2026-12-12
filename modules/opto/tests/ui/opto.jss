boot seed bundled   # TODO: among the bundled set still
# Opto, the optical leveller (E192): added from the synth's effects list, its page is the UI kit's blocks
# under the amplifier's front panel: the reduction's knob (blue), the VU meter showing the gain reduction, the gain's knob
# (green), the compress / limit switch (orange). The needle follows the sound and settles back when it stops.
# Run: jimos test. Goldens: golden/opto-*.png.

down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
press t3
down shift
press t3
up shift
press enc4                                  # into the effects to add
turn enc4 4                                 # drive, eq, delay, reverb, opto
expect ui right.selected == opto
press enc4
expect ui bar.crumbs == synth / 1/1 opto
expect ui label.enc1 == reduction
expect ui label.enc2 == gain
expect ui label.enc3 == mix
expect ui label.enc4 == mode
expect ui block.enc2 == +3.0 db
expect ui block.enc4 == compress
expect ui opto.reduction == 0                # no sound: no reduction, the needle at rest (0 VU)
expect ui opto.switch == compress
expect screen golden/opto-rest.png
expect visible

# A chord, squeezed hard: the needle swings left
turn enc1 40
down c4
down e4
down g4
wait 800
expect audio active
expect ui opto.reduction != 0
expect screen golden/opto-squeezed.png
up c4
up e4
up g4

# Limit: the switch down
turn enc4 1
expect ui block.enc4 == limit
expect ui opto.switch == limit
wait 3s                                      # the cell lets go: fast, then slowly
expect screen golden/opto-limit.png

# Shift: the tube on green
down shift
expect ui blocks == shift
expect ui block.shift.enc2.label == tube
up shift

# Help: the notes, and the controls from the names
down help
expect ui help == synth / opto
up help
