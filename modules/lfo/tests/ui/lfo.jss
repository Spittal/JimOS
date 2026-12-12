boot seed bundled   # TODO: among the bundled set still
# The LFO's page (the owner, 2026-12-07): the UI kit's default look. On top, the wave scrolling right to left past a
# red line (where it is now); below, a block an encoder: blue its shape, green its speed (a click: tempo sync, the
# beats and bars then scrolling past with the wave), white and orange the host's target and its parameter. Shift
# swaps the blocks for phase, depth and retrigger.
down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
down shift
press t4
up shift
press enc4
press enc4
expect ui bar.crumbs == synth / 1/1 lfo
expect ui blocks == main
expect ui lfo.window == free
expect ui block.enc1.label == shape
expect ui block.enc1 == sine
expect ui block.enc2.label == speed
expect ui block.enc2 == 0.9hz
expect ui block.enc3.label == target
expect ui block.enc3 == none                # nothing moved yet
expect ui block.enc4.label == param
turn enc4 1                                # orange: a target, gears, and its first parameter
expect ui block.enc3 == gears
expect ui block.enc4 == shape
turn enc4 1                                # its next parameter
expect ui block.enc4 == cutoff
wait 300ms
expect screen golden/lfo-free.png
turn enc2 20                               # faster: a hundredth of the range a detent
expect ui block.enc2 == 3.1hz
turn enc1 2                                # saw up
expect ui block.enc1 == saw up

# Green's click: tempo sync. Speed is now a division of the clock, a detent each, from 1 bar
press enc2
expect ui lfo.window == synced
expect ui block.enc2 == 1 bar
turn enc2 2
expect ui block.enc2 == 1/4
press play
wait 1s
expect screen golden/lfo-synced.png
press stop
press enc2                                 # free again: the rate as it was
expect ui block.enc2 == 3.1hz

# Shift: the shift layer's blocks in their place
down shift
expect ui blocks == shift
expect ui block.shift.enc1.label == phase
expect ui block.shift.enc2.label == depth
expect ui block.shift.enc2 == +49%
expect ui block.shift.enc3.label == retrigger
expect ui block.shift.enc3 == free
turn enc2 -30                              # depth through none to negative: the wave inverts
expect ui block.shift.enc2 == -10%
expect screen golden/lfo-shift.png
up shift
expect ui blocks == main
down help
expect ui hint.0 == blue turn: shape | shift: phase
expect ui hint.1 == green turn: speed | shift: depth
expect ui hint.2 == green click: tempo sync
up help
