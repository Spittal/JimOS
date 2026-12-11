# Bricks' own screen: four operators as toy bricks building towers on a blue plate, seen from above at an angle (the
# owner: isometric towers in the style of the stack page, keeping the hand), 1 blue, 2 green, 3 white, 4 orange; a
# brick resting on another modulates it, bricks side by side on the plate are heard; each brick's height is its level.
# Blue the algorithm (how they are put together), green the depth (the modulators' bricks taller), white the ratio (a
# modulator's studs, one a harmonic), orange the feedback (a loop round the top brick); with shift, blue the detune
# (the bricks out of line), green mod decay (in words), white mod sustain (the modulators' height at rest), orange the
# top ratio (the top brick's studs; a small stud between harmonics). The hand holds the top brick above its place and
# presses it home as the sound gets louder. Run: jimos test. Goldens: golden/bricks-*.png, looked at.
instrument synth bricks
press synth
expect ui bar.crumbs == synth / bricks
expect ui bricks.algorithm == stack
expect ui bricks.ratio == 2
expect ui bricks.top == 1
expect ui bricks.playing == no
expect screen golden/bricks-start.png       # the tower: 4 on 3 on 2 on 1, the hand holding 4 above it

# Blue: the stackings, one a detent
turn enc1 1
expect ui bricks.algorithm == branch
expect screen golden/bricks-branch.png      # 2 and 3 side by side on 1, 4 on 3
turn enc1 1
expect ui bricks.algorithm == 3 into 1
expect screen golden/bricks-three.png       # 2, 3 and 4 side by side on 1
turn enc1 1
expect ui bricks.algorithm == 2 + 2
expect screen golden/bricks-pairs.png       # 2 on 1 beside 4 on 3
turn enc1 1
expect ui bricks.algorithm == 1 into 3
expect screen golden/bricks-fan.png         # 4 across 1, 2 and 3
turn enc1 1
expect ui bricks.algorithm == parallel
expect screen golden/bricks-parallel.png    # all four on the plate
turn enc1 -5
expect ui bricks.algorithm == stack

# Green up, white to 5 (five studs), orange up (the loop); shift: orange to 3.5 (three studs and a half), blue detune
turn enc2 30
turn enc3 3
expect ui bricks.ratio == 5
turn enc4 40
down shift
turn enc4 5
turn enc1 40
up shift
expect ui bricks.top == 3.5
expect screen golden/bricks-turned.png

# Shift green: the modulators' decay, in words while it turns (the picture doesn't show it)
down shift
turn enc2 -10
up shift
expect ui bricks.words == mod decay 113 ms
expect screen golden/bricks-decay.png
wait 1500ms
expect ui bricks.words == none

# Played: the carriers light, the modulators swell as each note strikes, the hand presses the top brick home
down c4
down e4
down g4
wait 300ms
expect audio active
expect ui bricks.playing == yes
expect screen golden/bricks-playing.png
up c4
up e4
up g4
wait 4s
expect audio silent
expect ui bricks.playing == no
