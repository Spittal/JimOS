# ADR 0009's pages over a mode (the Platform lane's host hooks): T2's expression, the sequencer key, the tempo key,
# COM's album, the mixer key's T1, and shift + mic's sources.

# T2: gears declares "expression", so T2 shows the synth's expression (modules/playstyle); shift holds the play mode layer
down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
press t2
expect ui bar.crumbs == synth / voice
expect ui voice.layer == envelope
expect visible
turn enc1 5
down shift
expect ui voice.layer == play mode
turn enc1 1          # play mode: one choice a detent
up shift
down help
expect ui help == synth / voice
up help
# The bank is kept per sound (the sound file's VOIC chunk): sound 2 (never picked: its expression at its start,
# E335) changes its release, sound 1 keeps its own
turn enc4 -20
expect ui voice.release == 379 ms
press s2             # the number keys still choose sounds on this page
turn enc4 10
expect ui voice.release == 3.7 s
press s1
expect ui voice.release == 379 ms
press s2
expect ui voice.release == 3.7 s
press s1
press t1
expect ui bar.crumbs == synth / gears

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
expect ui list.rows == 5
expect ui list.selected == endless
expect ui list.value == on
expect ui row.4 == key
press enc1           # back
press drum           # drum has its own: still none chosen
press seq
expect ui bar.crumbs == sequencer / endless
press seq
press synth          # the synth's still on
expect ui bar.crumbs == synth / gears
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

# The arrows: the octave, shown big in the middle for a moment (the stock's)
press right
expect ui octave == 1
expect screen golden/m5-octave.png
press left
expect ui octave == 0
press right          # -3..+3 (the owner)
press right
press right
press right
expect ui octave == 3
press left
press left
press left
press left
press left
press left
press left
expect ui octave == -3
press right
press right
press right
expect ui octave == 0
wait 1100ms
expect no ui octave

# The transport works from every page (the owner): play from the synth page starts the tape and the click
press play
wait 200ms
press tempo
expect ui metronome.click == click on       # the click follows the tape
press tempo
press tape
expect ui tape.transport == play
press synth
press usb            # a page over the mode: still the tape's
press stop
press usb
press tape
expect ui tape.transport == stop
press tempo
expect ui metronome.click == click: play
press synth

# The tempo key: the metronome's page
press tempo
expect ui bar.mode == tempo
expect ui bar.crumbs == tempo / tempo
expect ui metronome.tempo == 120.0
press tempo          # tap tempo: the module's own (its MODE key)
press synth

# COM: album, the recorder
press usb
expect ui bar.mode == album
expect ui bar.crumbs == album / recorder
expect ui recorder.state == stop
press usb
expect ui bar.crumbs == synth / gears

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
press t3
expect ui bar.crumbs == master / no effects
press t1
expect ui bar.crumbs == master / mixer
press t2             # E300: the master module's place: nothing ships in it (tests/ui/master_place.jss)
expect ui bar.crumbs == master
expect ui empty == no masters installed
press t1
expect ui bar.crumbs == master / mixer
down shift
press t2             # shift + T2: the master modules installed: none
up shift
expect ui bar.crumbs == master / masters
expect ui empty == no masters installed
press enc1           # a blue click: back
expect ui bar.crumbs == master / mixer
down shift
press t1             # shift + T1: the mixers
up shift
expect ui bar.crumbs == master / mixers
expect ui list.selected == mixer
expect ui list.value == in use
press enc4
expect ui bar.crumbs == master / mixer
down shift
press t3
up shift
press enc4           # add new effect: the EQ is an effect as any other (E300), added from the effects list
turn enc4 1          # eq
press enc4
expect ui bar.crumbs == master / 1/1 eq

# T4: the modulators, exactly as the effects (the owner, 2026-12-03): with none, an empty state prompting shift + 4;
# shift + T4 the list, "add new modulator" with the modulators beside it; on its page white picks its target, orange
# the target's parameter
press synth
press t4
expect ui bar.crumbs == synth / no modulators
expect ui empty == no modulators
expect ui empty.hint.0 == shift+4: mods list
expect ui modulators == no modulators
down help
expect ui help == synth / no modulators
expect ui hint.3 == 4: mods | shift: list
up help
press enc4           # nothing is added from here
expect ui bar.crumbs == synth / no modulators
down shift
press t4
up shift
expect ui bar.crumbs == synth / modulators
expect ui left.0 == add new modulator
expect ui right.0 == lfo
expect screen golden/m5-mods-add.png
down help
expect ui help == modulators / add new modulator
expect ui hint.2 == orange click: choose a modulator
up help
press enc4           # into the modulators to add
expect ui bar.crumbs == synth / add modulator
expect ui columns.active == right
press enc4           # lfo, straight to its page
expect ui bar.crumbs == synth / 1/1 lfo
turn enc3 1          # the target: gears, then its first effect (none yet: gears stays)
turn enc4 1          # its next parameter
expect ui bar.crumbs == synth / 1/1 lfo
expect ui block.enc3 == gears
expect ui block.enc4 == cutoff
down help
expect ui help == synth / lfo
up help
# a second one, from the list; the list's bars are each LFO's shape (blue) and depth (green)
down shift
press t4
up shift
expect ui list.selected == lfo   # the list opens on the one shown
turn enc4 1          # add new modulator
press enc4
press enc4
expect ui bar.crumbs == synth / 2/2 lfo
turn enc4 2          # its target: gears' shape (the first parameter it can move)
down shift
press t4
up shift
expect ui list.rows == 3
expect ui list.selected == lfo
expect ui list.value == shape
turn enc1 2          # blue: the second's shape, from the list
expect screen golden/m5-modulators.png
down help
expect ui help == modulators / lfo
expect ui hint.0 == blue turn: shape
expect ui hint.1 == blue click: back
expect ui hint.3 == white click: on, off
expect ui hint.5 == orange click: open it | shift: delete it
up help
# shift + orange moves it, as an effect
down shift
turn enc4 -1
up shift
expect ui list.selected == lfo
expect ui list.value == shape
turn enc4 1
expect ui list.value != shape
# T4 shows the one shown last; a blue click from the list goes back to it
press enc1
expect ui bar.crumbs == synth / 1/2 lfo
press enc3           # white's click: off (the owner), and on again
expect ui bar.crumbs == synth / 1/2 lfo off
expect log off: lfo
down help
expect ui hint.4 == white click: on, off
up help
press enc3
expect ui bar.crumbs == synth / 1/2 lfo
# shift + orange click: the pop-up; orange deletes
down shift
press t4
up shift
down shift
press enc4
up shift
expect ui confirm == delete lfo?
press enc4
expect ui list.rows == 2
press enc1
expect ui bar.crumbs == synth / 1/1 lfo
press t1
expect ui bar.crumbs == synth / gears

# Shift + mic: the inputs (the owner, 2026-12-04: a list, as shift + tape's): the input modules (E212: the mic, the
# line in, a computer's sound, the radio, the library); the one chosen is the input for everything. An orange click
# uses the row's, heard, and opens its page (as the sequencers list, the owner, 2026-12-08); a blue click goes back
press synth
down shift
press mic
up shift
expect ui bar.crumbs == synth / inputs
expect ui list.rows == 5                    # mic, line in, usb in (E186), fm radio (E212), the library
expect ui row.2 == usb in
expect ui row.3 == fm radio
expect ui list.selected == mic
expect ui list.value == in use
turn enc4 1
expect ui list.selected == line in
expect screen golden/m5-inputs.png
press enc4                                  # the line in, heard: its page
expect ui bar.crumbs == input / line in
expect ui bar.status == line in
expect ui input.monitor == on
down shift
press mic
up shift
expect ui list.selected == line in
expect ui list.value == in use
press enc1                                  # back: nothing changed
expect ui bar.crumbs == input / line in
down shift
press mic
up shift
turn enc4 3
press enc4
expect ui bar.crumbs == input / library
expect ui empty == no samples
press mic                                   # on its page: monitoring off, the page stays
expect ui bar.crumbs == input / library
press synth
expect ui bar.crumbs == synth / gears
down shift
press mic
up shift
turn enc4 -4
press enc4                                  # back to the mic, heard: its page
expect ui bar.crumbs == input / mic
press mic                                   # the input off
expect ui input.monitor == off
press synth

# Shift + COM: the recorders (one so far: the album's); an orange click opens its page
down shift
press usb
up shift
expect ui bar.crumbs == synth / recorders
expect ui list.selected == recorder
expect ui list.value == in use
press enc4
expect ui bar.mode == album

# The number keys choose a sound of the synth or drum page shown last, from any page (the owner); the tape's and the
# mixer's pages keep them
press tempo
press s3
press synth
expect ui bar.crumbs == synth / 3 bricks: e.piano
press s1
