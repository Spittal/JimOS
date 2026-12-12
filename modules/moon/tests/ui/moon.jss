boot seed bundled   # TODO: among the bundled set still
# Moon, the tape echo: added to the synth from the effects list, its page the UI kit's blocks under a picture: a block
# of the moon seen from above at an angle (jim/iso.h) and an astronaut for each head playing, running laps round its
# flag while its echoes sound (standing, dimmed, when they don't), faint green copies behind it for the echoes'
# echoes. Blue turns the time,
# green the feedback (past 0.9 it sings on by itself, held by the tape), white chooses the heads; shift holds wow,
# tone, drive and spread. Run: jimos test. Goldens: golden/moon-*.png.

down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
down shift
press t3
up shift
press enc4                                  # orange click: into the effects to add
turn enc4 7                                 # drive, eq, delay, reverb, opto, filter, FWFFT, moon
press enc4
expect ui bar.crumbs == synth / 1/1 moon
expect ui block.enc1.label == time
expect ui block.enc1 == 372ms
expect ui block.enc2.label == feedback
expect ui block.enc2 == 46%
expect ui block.enc3.label == heads
expect ui block.enc3 == 2+3
expect ui block.enc4.label == mix
expect ui moon.astronauts == 2              # heads 2 and 3, standing: nothing to echo yet
expect screen golden/moon-still.png

# A note: its echoes, and the astronauts running with them
down c4
wait 150ms
up c4
wait 700ms
expect audio active
expect screen golden/moon-echoes.png

# All three heads: the third astronaut fades in
turn enc3 2
expect ui block.enc3 == 1+2+3
down e4
wait 150ms
up e4
wait 600ms
expect ui moon.astronauts == 3
expect screen golden/moon-three.png

# Shift: wow, tone, drive, spread
down shift
expect ui blocks == shift
expect ui block.shift.enc1.label == wow
expect ui block.shift.enc2.label == tone
expect ui block.shift.enc3.label == drive
expect ui block.shift.enc4.label == spread
expect visible
up shift

# Feedback to the top: the loop sings on long after the note, bounded
turn enc2 80
expect ui block.enc2 == 115%
down g4
wait 150ms
up g4
wait 3s
expect audio active
expect screen golden/moon-singing.png
turn enc2 -80                               # back down: it dies away
wait 6s
expect audio silent
