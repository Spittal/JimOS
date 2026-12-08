# Hot Tub's own screen (docs/drawing.md): a wooden hot tub, line art. Blue the steam (cutoff: taller as it opens),
# green rings on the water from the jets (resonance), white the bubbles (detune: more of them), orange the rim (lo-fi:
# smooth at none; it wavers and turns to steps, the lost bits). It bubbles with the sound: the steam rises, bubbles
# swell and pop, rings spread, the rim wavers; silent, it stands still. Run: jimos test. Goldens: golden/hottub-*.png,
# looked at before committing.

instrument synth hottub
press synth
expect ui bar.crumbs == synth / hottub
expect ui hottub.bubbling == no
expect screen golden/hottub-start.png       # still: a smooth rim, a little steam

down c4
down e4
down g4
wait 900ms
expect audio active
expect ui hottub.bubbling == yes
expect screen golden/hottub-bubbling.png

up c4
up e4
up g4
turn enc1 40                                # cutoff open: tall steam
turn enc2 40                                # resonance: rings on the water
turn enc3 60                                # detune: many bubbles
turn enc4 100                               # lo-fi all the way: the rim in steps, wavering
down c4
down g4
wait 700ms
expect screen golden/hottub-lofi.png
up c4
up g4
wait 5s
expect audio silent
expect ui hottub.bubbling == no
