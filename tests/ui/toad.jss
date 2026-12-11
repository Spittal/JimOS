# Toad's own screen (docs/drawing.md): a fat toad sitting in a swamp, seen from above at an angle; murky water over the
# whole picture, lily pads, reeds, flies. Blue the mouth (the vowel), green the swamp (murk: the water, its rings, the
# pads), white the flies (buzz), orange the throat's sac (size). It sings with the sound: the mouth opens into the
# vowel, the throat swells, it breathes in. Run: jimos test. Goldens: golden/toad-*.png, looked at before committing.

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
expect screen golden/toad-singing.png       # the mouth open, the tongue shows, the throat swollen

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
