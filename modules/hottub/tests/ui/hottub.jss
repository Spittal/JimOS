boot seed bundled   # TODO: among the bundled set still
# Hot Tub's own screen (docs/drawing.md; E367): a Russian Blue up to his neck in a barrel of hot water, seen from the
# side, in flat tones. Orange (lo-fi) shuts his eyes: none, wide open; all the way, shut. White (detune) is the
# ripples from his neck, none at none. Green (resonance) is the green in his eyes. Blue (cutoff) is how long his
# whiskers are. The steam is the sound: more and taller the louder, rising with it; silent, none, and only
# his breath moves: all of him a pixel up and down, every four seconds (E371).
# Run: jimos test. Goldens: golden/hottub-*.png, looked at before committing.

instrument synth hottub
press synth
expect ui bar.crumbs == synth / hottub
expect ui hottub.bubbling == no
expect screen golden/hottub-start.png       # still: no steam, his eyes open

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
turn enc1 40                                # cutoff open: long whiskers
turn enc2 40                                # resonance: his eyes green
turn enc3 60                                # detune: four ripples
turn enc4 100                               # lo-fi all the way: his eyes shut
down c4
down g4
wait 700ms
expect screen golden/hottub-lofi.png
up c4
up g4
wait 5s
expect audio silent
expect ui hottub.bubbling == no

turn enc1 -100                              # cutoff shut: stubs of whiskers
turn enc2 -100                              # no resonance: grey eyes
turn enc3 -100                              # no detune: no ripples
turn enc4 -100                              # no lo-fi: his eyes wide open
expect screen golden/hottub-plain.png
