boot seed bundled   # TODO: among the bundled set still
# FWFFT, the spectral effect: added to the synth from the effects list, its page the UI kit's blocks under a picture
# of stacked spectrum lines (the wet spectrum, newest at the front, each line hiding those behind it). Blue turns the
# smear, a click freezes the spectrum (it sounds on after the keys are up, the lines held); green shifts every bin;
# white gates (left: bands on 16ths, right: peaks); shift holds phase, scramble, blur/crush and hold. Run: jimos test. Goldens: golden/fwfft-*.png.

down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
down shift
press t3
up shift
press enc4                                  # orange click: into the effects to add
turn enc4 6                                 # drive, eq, delay, reverb, opto, filter, FWFFT
press enc4
expect ui bar.crumbs == synth / 1/1 FWFFT
expect ui block.enc1.label == smear
expect ui block.enc2.label == shift
expect ui block.enc2 == 0hz                 # no shift: the middle
expect ui block.enc3.label == gate
expect ui block.enc3 == off                 # two-sided: off in the middle
expect ui block.enc4.label == mix
expect ui fwfft.state == live
expect screen golden/fwfft-quiet.png        # no sound yet: flat lines

# A chord: the lines rise with its spectrum and move back as new ones come
down c4
down e4
down g4
wait 1200ms
expect audio active
expect screen golden/fwfft-chord.png
turn enc2 6                                 # up six bins: 1034 Hz
expect ui block.enc2 == +1033hz
wait 600ms
expect screen golden/fwfft-shifted.png
turn enc2 -6
turn enc3 -15                               # left: bands muted on 16ths
expect ui block.enc3 == bands 30%
turn enc3 30                                # right: all but the peaks
expect ui block.enc3 == peaks 29%
turn enc3 -15
expect ui block.enc3 == off

# Shift: phase, scramble, blur/crush, hold
down shift
expect ui blocks == shift
expect ui block.shift.enc1.label == phase
expect ui block.shift.enc1 == heard
turn enc1 50                                # the middle: every bin lined up, a robot
expect ui block.shift.enc1 == robot
turn enc2 40
expect ui block.shift.enc2 == 13 bins
expect ui block.shift.enc3.label == blur/crush
expect ui block.shift.enc3 == off
turn enc3 -15                               # left: blurred
expect ui block.shift.enc3 == blur 30%
turn enc3 30                                # right: crushed
expect ui block.shift.enc3 == 8 bins
expect ui block.shift.enc4.label == hold
expect ui block.shift.enc4 == off
turn enc4 30
expect ui block.shift.enc4 == 89ms           # on average
wait 500ms
expect ui block.shift.enc1 == robot           # still the shift layer
turn enc1 -50
turn enc2 -40
turn enc3 -15
turn enc4 -30
up shift

# Freeze: the spectrum held, sounding on after the keys are up; again: let go
press enc1
expect ui fwfft.state == frozen
expect ui block.enc1 == frozen
up c4
up e4
up g4
wait 1500ms
expect audio active
expect screen golden/fwfft-frozen.png
press enc1
expect ui fwfft.state == live
wait 1500ms
expect audio silent
