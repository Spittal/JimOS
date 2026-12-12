# E353: the mixer and a stereo pair. A tape that links two tracks tells the core (the tracks service's `stereo`), and
# the mixer pans the pair hard left and right: orange moves both levels, white is the pair's balance.
# The tape is the test one whose tracks link in pairs (test.reel.pairs, tests/modules: eight tracks, track key n links
# or parts tracks 2n - 1 and 2n): the session builds its own set, the mixer alone, then that tape and the test synth.
# Run: jimos module test mixer. Golden: golden/mixer-stereo.png.
boot seed none
module load build:jmod/test/test.reel.pairs.jmod
module load build:jmod/test/test.tone.jmod
press tape
wait 100ms
press t1                          # tracks 1-2 a stereo pair
press t4                          # 7-8 too
wait 100ms
expect ui reel.stereo == 9
press mixer                       # the core knows: the mixer pans them
expect ui bar.crumbs == master / mixer
expect ui mixer.stereo == 9
expect ui mixer.pan.1 == l50
expect ui mixer.pan.2 == r50
expect ui mixer.pan.3 == c
turn enc4 -9                      # orange: both levels
expect ui mixer.level.1 == 90
expect ui mixer.level.2 == 90
expect ui mixer.level.3 == 99
press s2                          # from track 2: the same pair
turn enc3 10                      # white: the pair's balance
expect ui mixer.balance.1 == r10
expect ui mixer.balance.2 == r10
expect screen golden/mixer-stereo.png

press tape                        # unlinked: the other way round works too
press t1
wait 100ms
expect ui reel.stereo == 8
press mixer
expect ui mixer.stereo == 8
expect ui mixer.pan.1 == r10      # the pair's balance stays as track 1's pan
expect ui mixer.pan.2 == c
