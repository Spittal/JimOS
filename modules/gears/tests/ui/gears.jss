boot seed bundled   # TODO: among the bundled set still
# Gears' own screen (E157; docs/plans/engine-series.md): a clock movement, isometric, each encoder a part in its
# colour (the owner, 2026-12-07, as the mockup, E176). Blue the shape (the driver, whose teeth are the wave), green
# the cutoff (how many gears turn), white the detune (the train out of line, the driver's ghost), orange the grind (the
# hub's ring, sparks); with shift, blue the sub (the ring underneath), green the resonance (rings round the last),
# white the envelope, orange grind after the filter (a choice: one detent flips it). Turning one changes only its
# part, nothing dims (E177); a whole wave is named top left. The gears turn with the sound. Run: jimos test.
# Goldens: golden/gears-*.png, looked at before committing.

down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
expect ui bar.crumbs == synth / gears
expect ui gears.teeth == saw
expect ui gears.gears == 4                  # the driver and three followers (cutoff 14000)
expect ui gears.turning == none             # nothing turned yet
expect screen golden/gears-start.png        # the saw's teeth, the ghost (detune)

# Blue: the teeth follow the shape, and the wave is named
turn enc1 -40                               # to the sine
expect ui gears.teeth == sine
expect ui gears.turning == blue
expect screen golden/gears-sine.png
wait 1500ms                                 # the name goes
turn enc1 20                                # between the sine and the saw: no name
expect ui gears.teeth == between
expect screen golden/gears-between.png
turn enc1 13                                # 33: the saw, named (a shape near a whole wave plays it, E154)
turn enc1 34                                # 67: the square
expect ui gears.teeth == square
expect screen golden/gears-square.png
wait 1500ms
expect ui gears.turning == none

# Green opens the filter: more gears; shift green rings the last; shift blue the sub's ring; orange grinds: the hub's
# ring, sparks where teeth meet
turn enc2 60                                # to the top
down shift
turn enc2 25
turn enc1 25
up shift
turn enc4 25
wait 1500ms
expect ui gears.gears == 7                  # the filter open: six followers
expect screen golden/gears-open.png

# Shift orange: grind after the filter, one detent each way
expect ui gears.grind == before
down shift
turn enc4 1
up shift
expect ui gears.grind == after
expect ui gears.turning == orange
down shift
turn enc4 -1
up shift
expect ui gears.grind == before
wait 1500ms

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
