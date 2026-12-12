# E353: the mixer and a stereo pair. A tape that links two tracks tells the core (the tracks service's `stereo`), and
# the mixer pans the pair hard left and right: orange moves both levels, white is the pair's balance.
# This session is about the mixer working with JimOS's tape (org.jimos.tape), a multitrack that links pairs (the test
# tape has none): it builds its own set, the mixer alone, then the tape and the test synth. It fails if the tape
# changes how a pair is linked. Run: jimos module test mixer. Golden: golden/mixer-stereo.png.
boot seed none
module load build:jmod/org.jimos.tape.jmod
module load build:jmod/test/test.tone.jmod
press tape
wait 1s                           # the tape's table is read from the storage first (E303)
down t1
press t2                          # held 1, pressed 2: tracks 1-2 a stereo pair
up t1
down shift                        # with shift: 7-8 too
down t3
press t4
up t3
up shift
expect ui tape.stereo == 1-2 7-8
wait 1500ms                       # the pop-up gone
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
down t2
press t1
up t2
expect ui tape.stereo == 7-8
press mixer
expect ui mixer.stereo == 8
expect ui mixer.pan.1 == r10      # the pair's balance stays as track 1's pan
expect ui mixer.pan.2 == c
