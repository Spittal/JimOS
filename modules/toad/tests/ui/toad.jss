boot seed bundled   # TODO: among the bundled set still
# Toad's own screen (docs/drawing.md, "A portrait"; E368): a frog after late Picasso, too big for the screen. Blue the
# profile down his face (the vowel: lips out at u, a long nose at i), green where it falls and how green the near half
# is (murk), white the great eye (buzz: bigger, whiter, and more eyes open on him), orange his throat's stripes (size).
# The sound is his mouth: shut in silence, open as far as it is loud, his tongue in it.
# Run: jimos test. Goldens: golden/toad-*.png, looked at before committing.

instrument synth toad
press synth
expect ui bar.crumbs == synth / toad
expect ui toad.singing == no
expect screen golden/toad-start.png         # silent: his mouth shut

down c4
down e4
wait 700ms
expect audio active
expect ui toad.singing == yes
expect screen golden/toad-singing.png       # his mouth open, the tongue in it

up c4
up e4
turn enc1 -40                               # u: the lips out, the nose short
turn enc2 25                                # murk: the profile further across, the near half greener
turn enc3 30                                # buzz: the great eye bigger and whiter
turn enc4 25                                # size: fatter stripes, further apart
down c4
wait 700ms
expect screen golden/toad-oo.png
up c4
wait 3s
expect audio silent
