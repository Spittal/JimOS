# Gears' own screen (E157; docs/plans/engine-series.md): a clock movement, isometric, each encoder a part in its
# colour (the owner, 2026-12-06). Blue how many gears turn (the cutoff), green the rings round the last (the
# resonance), white the driver whose teeth are the wave (the shape), orange the ring underneath (the sub); with shift,
# blue the hub's ring and sparks (the grind), orange the train out of line and the driver's ghost (the detune). While
# one turns the other parts dim, and a whole wave is named top left. The gears turn with the sound. Run: jimos test.
# Goldens: golden/gears-*.png, looked at before committing.

expect ui bar.crumbs == synth / gears
expect ui gears.teeth == saw
expect ui gears.gears == 4                  # the driver and three followers (cutoff 14000)
expect ui gears.turning == none             # the sound's load dims nothing
expect screen golden/gears-start.png        # the saw's teeth, the ghost (detune)

# White: the teeth follow the shape; the rest dims and the wave is named
turn enc3 -40                               # to the sine
expect ui gears.teeth == sine
expect ui gears.turning == white
expect screen golden/gears-sine.png
wait 1500ms                                 # the dimming passes
turn enc3 20                                # between the sine and the saw: no name
expect ui gears.teeth == between
expect screen golden/gears-between.png
turn enc3 13                                # 33: the saw, named (a shape near a whole wave plays it, E154)
turn enc3 34                                # 67: the square
expect ui gears.teeth == square
expect screen golden/gears-square.png
wait 1500ms
expect ui gears.turning == none

# Blue opens the filter: more gears; green rings the last; orange the sub's ring; shift blue grinds: the hub's
# ring, sparks where teeth meet
turn enc1 60                                # to the top
turn enc2 25
turn enc4 25
down shift
turn enc1 25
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
