boot seed bundled   # TODO: among the bundled set still
# Collage's own screen (docs/drawing.md; the mockup the owner chose): Polaroid portraits, the group centred. Blue the
# frames (count), green the yarn and how far apart they hang (spread), white how the people move (the wave), orange
# how hard (energy). They move only while it sounds. Run: jimos test. Goldens: golden/collage-*.png, looked at.

instrument synth collage
press synth
expect ui bar.crumbs == synth / collage
expect screen golden/collage-start.png      # piled near the middle, still

down c4
down e4
down g4
wait 900ms
expect audio active
expect screen golden/collage-playing.png    # singing, swaying
up c4
up e4
up g4

turn enc1 60                                # count: eight (to the top)
expect ui collage.photos == 8
turn enc2 40                                # spread: hung apart, the yarn between
turn enc3 30                                # moves: the square: they spin
turn enc4 30                                # energy: motion marks
down c4
wait 900ms
expect screen golden/collage-spread.png
up c4
wait 3s
expect audio silent
