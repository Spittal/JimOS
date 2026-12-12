boot seed bundled   # TODO: among the bundled set still
# Halo (a lush, long reverb with a shimmer, an effect): on top, a halo of rings in perspective, born at the middle and
# travelling out while the tail sounds, fading as they go (sooner with a dark tone), reaching as far as the space; the
# shimmer puts white sparks on them; silent, a faint still halo; frozen (blue's click), the rings stop where they are.
# Blue space (size and decay together, shown as the decay time), green tone, white shimmer, orange mix; shift:
# pre-delay, low cut, motion, width. Run: jimos test. Goldens: golden/halo-*.png, looked at before committing.

down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
down shift
press t3
up shift
press enc4                                  # into the effects to add
turn enc4 9
expect ui right.selected == halo
press enc4                                  # add it: its page
expect ui bar.crumbs == synth / 1/1 halo
expect log added halo
expect ui blocks == main
expect ui block.enc1.label == space
expect ui block.enc1 == 5.3 sec
expect ui block.enc2.label == tone
expect ui block.enc3.label == shimmer
expect ui block.enc4.label == mix
expect ui halo.glow == 0                    # silence: a faint, still halo
expect ui halo.frozen == no
expect screen golden/halo-still.png

# A chord: the rings travel out, bright with the tail
down c4
down e4
down g4
wait 1s
expect ui halo.glow != 0
expect screen golden/halo-ringing.png

# More space and the shimmer: wider rings, sparks on them
turn enc1 30
turn enc3 70
turn enc4 30
wait 1s
expect ui block.enc1 == 11 sec
expect screen golden/halo-shimmer.png
up c4
up e4
up g4

# Freeze (blue's click): the tail held, the rings stop
press enc1
expect ui halo.frozen == yes
wait 2s
expect ui halo.glow != 0
expect screen golden/halo-frozen.png
press enc1
expect ui halo.frozen == no

# Shift: the second layer
down shift
expect ui blocks == shift
expect ui block.shift.enc1.label == pre-delay
expect ui block.shift.enc1 == 22ms
expect ui block.shift.enc2.label == low cut
expect ui block.shift.enc2 == 79hz
expect ui block.shift.enc3.label == motion
expect ui block.shift.enc4.label == width
up shift
