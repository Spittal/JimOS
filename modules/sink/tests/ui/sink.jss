boot seed bundled   # TODO: among the bundled set still
# Sink's own screen (docs/drawing.md, jim/iso.h): a block of counter, a round basin and a square-piped tap, seen from
# above at an angle. Blue the stream (sync: its ripples are the sound's wave, the slave's cycles in each master cycle,
# torn where the master restarts it), green the tap's lever (shape, saw to triangle), white the rings on the water and
# the splash (bright), orange the swirl in the basin (sweep). It flows with the sound: the stream thickens and falls,
# the rings spread, the swirl turns; silent, it stands still. Run: jimos test. Goldens: golden/sink-*.png, looked at
# before committing.

instrument synth sink
press synth
expect ui bar.crumbs == synth / sink
expect ui sink.flowing == no
expect screen golden/sink-start.png         # still: a thin stream showing the wave

down c4
down g4
wait 700ms
expect audio active
expect ui sink.flowing == yes
expect screen golden/sink-flowing.png       # the stream thick and falling, the sweep pushing the ripples closer

up c4
up g4
turn enc1 40                                # sync up: more ripples a master cycle
turn enc2 50                                # the triangle: the lever turned round
turn enc3 25                                # brighter: stronger rings, more splash
turn enc4 60                                # a deep sweep: the swirl long
down e4
wait 500ms
expect screen golden/sink-turned.png
up e4
wait 3s
expect audio silent
expect ui sink.flowing == no
