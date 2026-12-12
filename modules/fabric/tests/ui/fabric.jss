boot seed bundled   # TODO: among the bundled set still
# Fabric's own screen (docs/drawing.md, jim/iso.h): a Jacquard loom seen from above at an angle, weaving a cloth out of
# what is played. Blue the table (the pattern: the cards' holes, which threads lift, how they lie), green the
# position (the weft and its shuttle; it moves the pattern along), white the tightness (the frame brighter, more
# threads, less sag), orange the spread (a second ply). It weaves only while it sounds, each row as bright as it was
# loud, and the cloth folds onto a pile that never gets higher. Run: jimos test. Goldens: golden/fabric-*.png, looked
# at before committing.

instrument synth fabric
press synth
expect ui bar.crumbs == synth / fabric
expect ui fabric.table == grid
expect screen golden/fabric-start.png       # the loom, still: nothing woven yet

turn enc1 2                                 # zigzag
expect ui fabric.table == zigzag
turn enc2 20                                # position: the green strings slide
turn enc3 30                                # tightness: more strings
turn enc4 30                                # spread: the orange ply
down f3
down a3
wait 800ms
expect audio active
expect screen golden/fabric-playing.png     # weaving: rows on the cloth, the shuttle across
up f3
up a3
turn enc1 2                                 # braid
expect ui fabric.table == braid
wait 3s
expect audio silent
expect screen golden/fabric-braid.png
