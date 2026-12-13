# The sequencer key with the endless sequencer (ADR 0009; once a part of m5_pages.jss, whose core part runs on the
# core's test modules now). Run: jimos module test endless. Goldens: golden/m5-endless*.png.
# A module's session has no other module of its kind (docs/modules.md, "Sessions"): the list of sequencers wants a second, so the
# test note effect (octave) is loaded beside endless.
module load build:jmod/test/test.octave.jmod
wait 5s                                     # the bar's "loaded" notice gone
down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
# The sequencer key (the owner, as stock): off, it comes on with its page; on, from another page, it opens its page;
# on its page, it goes off (the owner, 2026-12-07); off, the page is an empty state. With none chosen yet, the first (endless) comes on. Shift + it: the list.
press seq
expect ui bar.crumbs == sequencer / endless
expect screen golden/m5-endless.png
expect ui endless.edit == 1                 # the blue bar under the step being edited (the owner)
down shift           # shift + keys enter notes; the bar moves on
press c4
press e4
press g4
up shift
expect ui endless.edit == 4
expect screen golden/m5-endless-notes.png
press seq
expect ui bar.crumbs == sequencer / off
expect ui empty == sequencer off
expect visible
press synth          # a mode key leaves the page
press seq            # from the synth page: on again, and its page
expect ui bar.crumbs == sequencer / endless
down shift           # shift + it: the sequencers
press seq
up shift
expect ui bar.crumbs == synth / sequencers
expect ui list.rows == 2                     # by name: endless, then the test note effect (octave)
expect ui list.selected == endless
expect ui list.value == on
expect ui row.1 == octave
press enc1           # back
press drum           # drum has its own: still none chosen
press seq
expect ui bar.crumbs == sequencer / endless
press seq
press synth          # the synth's still on
expect ui bar.crumbs == synth / tone
press seq            # on, from another page: its page, still on
expect ui bar.crumbs == sequencer / endless
press seq            # on its page: off
expect ui bar.crumbs == sequencer / off
press synth
# From tape or mixer (the owner, 2026-12-04): the sequencer of the instrument the keyboard plays, its page as it is
# (on or off), in its mode
press tape
press seq
expect ui bar.crumbs == sequencer / off      # the synth's (the keyboard plays the synth), off
press drum
press seq            # the drum's on
press mixer
press seq
expect ui bar.crumbs == sequencer / endless  # the drum's (the keyboard plays the drum), still on
press c4
expect ui bar.crumbs == sequencer / endless
press seq            # on its page: off
expect ui bar.crumbs == sequencer / off
press synth

