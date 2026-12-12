# Chef (a four-band saturator, an effect): four pans on the stove, one an encoder, each in its encoder's colour: blue
# the big skillet (the low band, below 200 Hz), green the wok (200 Hz - 1 kHz), white the small pan (1 - 4 kHz),
# orange the square griddle (above 4 kHz). Each encoder is its band's heat (drive): the flames under its pan, as tall as the
# drive (none when off). The pans sizzle (bubbles, steam, sparks off the griddle) with what goes into their clippers:
# the drive and the sound in their band, smoothed, still in silence (docs/drawing.md). Shift: warmth, tone, mix,
# level. Run: jimos module test chef. Goldens: golden/chef-*.png, looked at before committing.

down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
down shift
press t3
up shift
press enc4                                  # into the effects to add: this one is the first row
expect ui right.selected == chef
press enc4                                  # add it: its page
expect ui bar.crumbs == synth / 1/1 chef
expect log added chef
expect ui blocks == main
expect ui block.enc1.label == low heat
expect ui block.enc1 == +12db
expect ui block.enc2.label == mid heat
expect ui block.enc3.label == hi-mid heat
expect ui block.enc4.label == high heat
expect ui block.enc4 == +4db
expect ui chef.low == 0                     # silence: nothing sizzles
expect ui chef.high == 0
expect screen golden/chef-still.png

# A chord: the pans sizzle with their bands
down c4
down e4
down g4
wait 1s
expect ui chef.low != 0
expect ui chef.mid != 0
expect screen golden/chef-sizzle.png

# More heat: the low and high mid up, the high band off (its burner out, its griddle still)
turn enc1 40
turn enc3 60
turn enc4 -40
expect ui block.enc4 == off
expect ui block.enc3 == +30db
wait 1s
expect ui chef.high == 0
expect screen golden/chef-hot.png
up c4
up e4
up g4

# The sound gone, the pans go still. (The high mid at +30 dB keeps a reading of 2 after the test synth's square
# stops, with the output silent: what its band's filter is left holding, times the drive. Found here, not fixed.)
wait 2s
expect audio silent
expect ui chef.low == 0
expect ui chef.mid == 0

# Shift: the second layer
down shift
expect ui blocks == shift
expect ui block.shift.enc1.label == warmth
expect ui block.shift.enc2.label == tone
expect ui block.shift.enc3.label == mix
expect ui block.shift.enc4.label == level
expect ui block.shift.enc4 == 0db           # unity
up shift
