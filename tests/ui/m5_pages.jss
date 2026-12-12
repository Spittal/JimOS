# ADR 0009's pages over a mode (the Platform lane's host hooks): T2's expression, the sequencer key, the tempo key,
# COM's album, the mixer key's T1, and shift + mic's sources, on the core's test modules (tests/modules). What the
# sequencer and the mixer themselves show on these keys: tests/ui/endless_key.jss, tests/ui/mixer_tracks.jss.
boot seed tests
down synth                                  # the OS starts on the multitrack (the owner, 2026-12-09): this session's synth page
up synth
# T2: the channel's expression module (the synth's: style)
press t2
expect ui bar.crumbs == synth / style
expect ui encoder.enc3 == 70
expect visible
down help
expect ui help == synth / style
up help
# Its settings are kept per sound: sound 2 (never picked: its expression at its start, E335) changes one, sound 1
# keeps its own
turn enc3 -20
expect ui encoder.enc3 == 50
press s2             # the number keys still choose sounds on this page
expect ui encoder.enc3 == 70
turn enc3 10
expect ui encoder.enc3 == 80
press s1
expect ui encoder.enc3 == 50
press s2
expect ui encoder.enc3 == 80
press s1
press t1
expect ui bar.crumbs == synth / tone
# The sequencer key (the owner, as stock): off, it comes on with its page; on, from another page, it opens its page;
# on its page, it goes off (the owner, 2026-12-07); off, the page is an empty state. With none chosen yet, the first
# comes on. Shift + it: the list of them
press seq
expect ui bar.crumbs == sequencer / octave
expect ui block.enc1 == 12 st
press seq
expect ui bar.crumbs == sequencer / off
expect ui empty == sequencer off
expect visible
press synth          # a mode key leaves the page
press seq            # from the synth page: on again, and its page
expect ui bar.crumbs == sequencer / octave
down shift           # shift + it: the sequencers
press seq
up shift
expect ui bar.crumbs == synth / sequencers
expect ui list.rows == 1
expect ui list.selected == octave
expect ui list.value == on
press enc1           # back
press drum           # drum has its own: still none chosen
press seq
expect ui bar.crumbs == sequencer / octave
press seq
press synth          # the synth's still on
expect ui bar.crumbs == synth / tone
press seq            # on, from another page: its page, still on
expect ui bar.crumbs == sequencer / octave
press seq            # on its page: off
expect ui bar.crumbs == sequencer / off
press synth
# From the multitrack or the mixer (the owner, 2026-12-04): the sequencer of the instrument the keyboard plays, its
# page as it is (on or off), in its mode
press tape
press seq
expect ui bar.crumbs == sequencer / off      # the synth's (the keyboard plays the synth), off
press drum
press seq            # the drum's on
press mixer
press seq
expect ui bar.crumbs == sequencer / octave   # the drum's (the keyboard plays the drum), still on
press c4
expect ui bar.crumbs == sequencer / octave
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

# The transport works from every page (the owner): play from the synth page starts the multitrack
press play
wait 200ms
press tape
expect ui reel.state == rolling
press synth
press usb            # a page over the mode: still the multitrack's
press stop
press usb
press tape
expect ui reel.state == stopped
press synth
# The tempo key: the clock module's page
press tempo
expect ui bar.mode == tempo
expect ui bar.crumbs == tempo / tick
expect ui encoder.enc1 == 120.0
press tempo          # on its page the key is the module's own
press synth
# COM: album, the recorder
press usb
expect ui bar.mode == album
expect ui bar.crumbs == album / disc
press usb
expect ui bar.crumbs == synth / tone
# The mixer key: T1 the mixer, T3 the master's effects
press mixer
expect ui bar.crumbs == master / desk
press t3
expect ui bar.crumbs == master / no effects
press t1
expect ui bar.crumbs == master / desk
press t2             # E300: the master module's place: none in this set (tests/ui/master_place.jss)
expect ui bar.crumbs == master
expect ui empty == no masters installed
press t1
expect ui bar.crumbs == master / desk
down shift
press t2             # shift + T2: the master modules installed: none
up shift
expect ui bar.crumbs == master / masters
expect ui empty == no masters installed
press enc1           # a blue click: back
expect ui bar.crumbs == master / desk
down shift
press t1             # shift + T1: the mixers
up shift
expect ui bar.crumbs == master / mixers
expect ui list.selected == desk
expect ui list.value == in use
press enc4
expect ui bar.crumbs == master / desk
down shift
press t3
up shift
press enc4           # add new effect: the master's rack takes any effect, added from the effects list
turn enc4 1          # the second
press enc4
expect ui bar.crumbs == master / 1/1 gain 2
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
expect ui right.0 == ramp
expect screen golden/m5-mods-add.png
down help
expect ui help == modulators / add new modulator
expect ui hint.2 == orange click: choose a modulator
up help
press enc4           # into the modulators to add
expect ui bar.crumbs == synth / add modulator
expect ui columns.active == right
press enc4           # ramp, straight to its page
expect ui bar.crumbs == synth / 1/1 ramp
turn enc3 1          # the target: the instrument, then its first effect (none yet: the instrument stays)
turn enc4 1          # its next parameter
expect ui bar.crumbs == synth / 1/1 ramp
expect ui block.enc3 == tone
expect ui block.enc4 == shape
down help
expect ui help == synth / ramp
up help
# a second one, from the list; the list's bars are each one's first two settings (blue and green)
down shift
press t4
up shift
expect ui list.selected == ramp  # the list opens on the one shown
turn enc4 1          # add new modulator
press enc4
press enc4
expect ui bar.crumbs == synth / 2/2 ramp
turn enc4 2          # its target: tone's level
down shift
press t4
up shift
expect ui list.rows == 3
expect ui list.selected == ramp
expect ui list.value == level
turn enc1 2          # blue: the second's rate, from the list
expect screen golden/m5-modulators.png
down help
expect ui help == modulators / ramp
expect ui hint.0 == blue turn: rate
expect ui hint.1 == blue click: back
expect ui hint.3 == white click: on, off
expect ui hint.5 == orange click: open it | shift: delete it
up help
# shift + orange moves it, as an effect
down shift
turn enc4 -1
up shift
expect ui list.selected == ramp
expect ui list.value == level
turn enc4 1
expect ui list.value != level
# T4 shows the one shown last; a blue click from the list goes back to it
press enc1
expect ui bar.crumbs == synth / 1/2 ramp
press enc3           # white's click: off (the owner), and on again
expect ui bar.crumbs == synth / 1/2 ramp off
expect log off: ramp
down help
expect ui hint.2 == white click: on, off
up help
press enc3
expect ui bar.crumbs == synth / 1/2 ramp
# shift + orange click: the pop-up; orange deletes
down shift
press t4
up shift
down shift
press enc4
up shift
expect ui confirm == delete ramp?
press enc4
expect ui list.rows == 2
press enc1
expect ui bar.crumbs == synth / 1/1 ramp
press t1
expect ui bar.crumbs == synth / tone

# Shift + mic: the inputs (the owner, 2026-12-04: a list, as shift + tape's): the input modules; the one chosen is
# the input for everything. An orange click uses the row's, heard, and opens its page (as the sequencers list, the
# owner, 2026-12-08); a blue click goes back
press synth
down shift
press mic
up shift
expect ui bar.crumbs == synth / inputs
expect ui list.rows == 2
expect ui row.1 == feed 2
expect ui list.selected == feed
expect ui list.value == in use
turn enc4 1
expect ui list.selected == feed 2
expect screen golden/m5-inputs.png
press enc4                                  # the second, heard: its page
expect log os: input: feed 2
expect ui bar.crumbs == input / feed 2
expect ui bar.status == feed 2              # heard: the bar says which
down shift
press mic
up shift
expect ui list.selected == feed 2
expect ui list.value == in use
press enc1                                  # back: nothing changed
expect ui bar.crumbs == input / feed 2
press mic                                   # on its page: monitoring off, the page stays
expect ui bar.crumbs == input / feed 2
expect no ui bar.status
press synth
expect ui bar.crumbs == synth / tone
down shift
press mic
up shift
turn enc4 -1
press enc4                                  # back to the first, heard: its page
expect ui bar.crumbs == input / feed
expect ui bar.status == feed
press mic                                   # the input off
expect no ui bar.status
press synth
# Shift + COM: the recorders (one here); an orange click opens its page
down shift
press usb
up shift
expect ui bar.crumbs == synth / recorders
expect ui list.selected == disc
expect ui list.value == in use
press enc4
expect ui bar.mode == album
# The number keys choose a sound of the synth or drum page shown last, from any page (the owner); the multitrack's
# and the mixer's pages keep them
press tempo
press s3
press synth
expect ui bar.crumbs == synth / 3 tone: sharp
press s1
