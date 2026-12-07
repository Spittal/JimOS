# Toad's own screen (docs/drawing.md; the mockup the owner chose): a toad front on in contour lines, in shallow
# water, flies round it. Blue the mouth (the vowel), green the water's ripples (murk), white the flies (buzz), orange
# the throat (size). It sings with the sound: the mouth opens into the vowel, the head leans back, the throat pulses.
# Run: jimos test. Goldens: golden/toad-*.png, looked at before committing.

instrument synth toad
press synth
expect ui bar.crumbs == synth / toad
expect ui toad.singing == no
expect screen golden/toad-start.png         # still: "ah", the mouth a little open

down c4
down e4
wait 700ms
expect audio active
expect ui toad.singing == yes
expect screen golden/toad-singing.png       # the jaw drops, the head leans back, the tongue shows

up c4
up e4
turn enc1 -40                               # u: a round mouth
turn enc2 25                                # murk: ripples
turn enc3 30                                # buzz: more flies
turn enc4 25                                # size: the throat swells
down c4
wait 700ms
expect screen golden/toad-oo.png
up c4
wait 3s
expect audio silent
