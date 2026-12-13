# Part 2 (tests/live/empty/run.sh): started again on the same store. The clocks and the master module are installed
# as before, and both places are empty still: the setup says the owner emptied them, which is not a place never
# filled. A module arriving (pushed into RAM: empty places are looked at again) changes nothing. Then the owner
# chooses a clock again, the second one.
wait 2s
expect log setup restored
expect no log source: tick
expect no log source: trim
down shift
press tempo
up shift
expect ui list.rows == 3
expect ui list.selected == none
expect ui list.value == in use
press enc1
press tempo
expect ui empty == no clock

press mixer
down shift
press t2
up shift
expect ui list.rows == 2
expect ui list.selected == none
expect ui list.value == in use
press enc1

# nothing changed: not saved again
wait 8s
expect no log setup saved

# a module arrives: the emptied places stay empty
module load build:jmod/test/test.gain3.jmod
wait 500ms
expect log loaded test.gain3
expect no log source: tick
expect no log source: trim
press tempo
expect ui empty == no clock

# a module chosen after "none" stays
down shift
press tempo
up shift
turn enc4 2
expect ui list.selected == tick 2
press enc4
expect ui bar.crumbs == tempo / tick 2
press synth                      # (the mode the next start comes back in: there the mixer key opens the mixer)
wait 10s
expect log setup saved
