boot seed bundled   # TODO: among the bundled set still
# Filter, the multimode filter (E192): added from the synth's effects list, its page is the UI kit's blocks
# under the filter's response, drawn live: the curve in the cutoff's blue, a green ring at the resonance's peak, and when
# the envelope opens it, the response at the control's cutoff faded behind and an orange line to where the sound took it.
# Run: jimos test. Goldens: golden/filter-*.png.

down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
press t3
down shift
press t3
up shift
press enc4                                  # into the effects to add
turn enc4 5                                 # drive, eq, delay, reverb, opto, filter
expect ui right.selected == filter
press enc4
expect ui bar.crumbs == synth / 1/1 filter
expect ui label.enc1 == cutoff
expect ui label.enc2 == resonance
expect ui label.enc3 == mode
expect ui label.enc4 == envelope
expect ui block.enc3 == low
expect screen golden/filter-low.png
expect visible

# Resonance up, the cutoff down: the peak rises and moves left
turn enc2 50
turn enc1 -15
expect screen golden/filter-resonant.png

# The mode morphs: band, then high
turn enc3 50
expect ui block.enc3 == band
expect screen golden/filter-band.png
turn enc3 50
expect ui block.enc3 == high
expect screen golden/filter-high.png

# Back to low-pass, the envelope up, a chord: the sound opens the cutoff
turn enc3 -100
turn enc1 -15
turn enc4 70
down c4
down e4
down g4
wait 500
expect audio active
expect screen golden/filter-envelope.png
up c4
up e4
up g4

# Shift: drive on blue, mix on white
down shift
expect ui blocks == shift
expect ui block.shift.enc1.label == drive
expect ui block.shift.enc3.label == mix
up shift

down help
expect ui help == synth / filter
up help
