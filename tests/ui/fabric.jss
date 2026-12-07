# Fabric's own screen (docs/drawing.md; the mockup): woven strings, straight on. Blue the table (how the strings lie),
# green the position (the green strings slide), white the tightness (more strings, brighter bars), orange the spread
# (a second ply). The strings vibrate with the sound, each with its own harmonic. Run: jimos test. Goldens:
# golden/fabric-*.png, looked at before committing.

instrument synth fabric
press synth
expect ui bar.crumbs == synth / fabric
expect ui fabric.table == grid
expect screen golden/fabric-start.png       # grid, still: over and under

turn enc1 2                                 # zigzag
expect ui fabric.table == zigzag
turn enc2 20                                # position: the green strings slide
turn enc3 30                                # tightness: more strings
turn enc4 30                                # spread: the orange ply
down f3
down a3
wait 800ms
expect audio active
expect screen golden/fabric-playing.png     # the strings vibrate
up f3
up a3
turn enc1 2                                 # braid
expect ui fabric.table == braid
wait 3s
expect audio silent
expect screen golden/fabric-braid.png
