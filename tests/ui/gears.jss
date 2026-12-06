# Gears' own screen (E157; docs/plans/engine-series.md): a clock movement, isometric, each encoder a part in its
# colour. Blue the teeth (the wave), green how many gears turn (the cutoff), white the train out of line and the
# driver's ghost (the detune), orange the hub's ring and the sparks (the grind). While one turns the other parts dim,
# and a whole wave is named top left. The gears turn with the sound. Run: jimos test. Goldens: golden/gears-*.png,
# looked at before committing.

expect ui bar.crumbs == synth / gears
expect ui gears.teeth == saw
expect ui gears.gears == 4                  # the driver and three followers (cutoff 14000)
expect ui gears.turning == none             # the sound's load dims nothing
expect screen golden/gears-start.png        # the saw's teeth, the ghost (detune)

# Blue: the teeth follow the shape; the rest dims and the wave is named
turn enc1 -40                               # to the sine
expect ui gears.teeth == sine
expect ui gears.turning == blue
expect screen golden/gears-sine.png
wait 1500ms                                 # the dimming passes
turn enc1 20                                # between the sine and the saw: no name
expect ui gears.teeth == between
expect screen golden/gears-between.png
turn enc1 13                                # 33: the saw, named (a shape near a whole wave plays it, E154)
turn enc1 34                                # 67: the square
expect ui gears.teeth == square
expect screen golden/gears-square.png
wait 1500ms
expect ui gears.turning == none

# Green opens the filter: more gears; orange grinds: the hub's ring, sparks where teeth meet; shift: the sub's ring
turn enc2 60                                 # to the top
turn enc4 25
down shift
turn enc1 25
turn enc2 25
up shift
wait 1500ms
expect ui gears.gears == 7                  # the filter open: six followers
expect screen golden/gears-open.png

# Played: the gears turn with the sound, and stop when it stops
down c4
down g4
wait 600ms
expect audio active
expect screen golden/gears-playing.png
up c4
up g4
wait 3s
expect audio silent
