boot seed bundled   # TODO: among the bundled set still
# The mixer's tracks by the keys (once a part of m5_pages.jss, whose core part runs on the core's test modules now).
# Run: jimos module test mixer.
# The mixer key: T1 the mixer, T3 the master's effects. On the mixer the number keys 1-8 choose a track, left and
# right step through them (the owner, 2026-12-04); orange its level, white its pan, blue and green its sends (E350)
press mixer
expect ui bar.crumbs == master / mixer
press s5                                    # the number key 5: track 5
expect ui mixer.selected == 5
press s3
expect ui mixer.selected == 3
press right
expect ui mixer.selected == 4
turn enc4 -10                               # orange: its level, shown by its meter for a moment (E350)
turn enc3 8                                 # white: its pan
turn enc1 25                                # blue: its send 1
turn enc2 60                                # green: its send 2
expect ui mixer.send1.4 == 25
expect ui mixer.send2.4 == 60
expect ui mixer.level.4 == 89
expect ui mixer.pan.4 == r8
