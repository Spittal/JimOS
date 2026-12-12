boot seed bundled   # TODO: among the bundled set still
# The voice page's pages (E295; modules/playstyle): T2 in synth mode opens the envelope, as the OP-1's; an orange
# click goes on to the notes page (voices, note priority, glide's options; with shift velocity and key tracking) and
# to the tuning page (a note's cents, A, a scale; with shift fine steps and the scale's root) and to the per-note
# page (E325: a note's own bend range, what its pressure does); a blue click goes back. Each setting is the core's
# (the expression service): the instrument plays by it at once.
# Run: jimos test. Goldens: golden/expression-notes.png, -touch.png, -tuning.png, -tuning-fine.png,
# -per-note.png, looked at.

press synth
press t2
expect ui voice.page == envelope
turn enc4 -100                                   # the shortest release, to hear a voice end
expect ui voice.release == 5.0 ms
press enc1                                       # a blue click on the first page: nowhere to go back to
expect ui voice.page == envelope

press enc4                                       # an orange click: the notes page
expect ui bar.crumbs == synth / voice
expect ui voice.page == notes
expect ui voice.layer == notes
expect ui voice.voices == 8
expect ui voice.priority == last
expect ui voice.glide_on == always
expect ui voice.glide_by == time
expect no ui voice.attack

# The voice count is heard: with one voice a second key takes the first one's voice, so letting the second go
# leaves silence while the first is still held; with eight the first still sounds
turn enc1 -7
expect ui voice.voices == 1
down c4
wait 100ms
down e4
wait 100ms
up e4
wait 400ms
expect audio silent
up c4
turn enc1 4
expect ui voice.voices == 5
down c4
wait 100ms
down e4
wait 100ms
up e4
wait 400ms
expect audio active
up c4
turn enc2 1
expect ui voice.priority == lowest
turn enc3 1
expect ui voice.glide_on == legato
turn enc4 1
expect ui voice.glide_by == rate
expect screen golden/expression-notes.png

down help                                        # help: this page's controls, and where the clicks go
expect ui hint.0 == blue turn: voices | shift: velocity
expect ui hint.1 == blue click: envelope
expect ui hint.5 == orange click: tuning
up help

down shift                                       # the second row: velocity and key tracking
expect ui voice.layer == touch
expect ui voice.velocity == 100%
expect ui voice.vel_times == off
expect ui voice.key_level == off
expect ui voice.key_times == off
turn enc1 -30
expect ui voice.velocity == 70%
turn enc2 20
expect ui voice.vel_times == +40%
turn enc3 -25
expect ui voice.key_level == -50%
turn enc4 40
expect ui voice.key_times == +80%
expect screen golden/expression-touch.png
up shift
down c4                                          # still a note with them all off their defaults
wait 100ms
expect audio active
up c4

press enc4                                       # on: the tuning page
expect ui voice.page == tuning
expect ui voice.note == a
expect ui voice.cents == 0.0
expect ui voice.a == 440.0 hz
expect ui voice.scale == equal
turn enc4 1                                      # a scale: just intonation from C
expect ui voice.scale == just
expect ui voice.cents == -15.6
turn enc3 -8                                     # A = 432 Hz
expect ui voice.a == 432.0 hz
expect screen golden/expression-tuning.png
turn enc1 -5                                     # the note: e
expect ui voice.note == e
expect ui voice.cents == -13.7
down shift
expect ui voice.layer == tuning fine
turn enc4 2                                      # the scale's root: d
expect ui voice.root == d
turn enc2 -3                                     # e, three tenths of a cent down: no longer the scale
expect ui voice.fine_cents == +3.6
expect screen golden/expression-tuning-fine.png
up shift
expect ui voice.scale == custom
down c4
wait 100ms
expect audio active
up c4
press enc4                                       # on: the per-note page (E325), a note's own bend and pressure
expect ui voice.page == per-note
expect ui voice.note_bend == 48 st
expect ui voice.pressure == level
expect no ui voice.note
turn enc1 -36                                    # a note's bend: 12 semitones
expect ui voice.note_bend == 12 st
turn enc2 -1
expect ui voice.pressure == off
turn enc2 1
expect ui voice.pressure == level
expect ui voice.bend_glide == 11 ms              # E352: the bend glide, at its default the bend as it always was
expect screen golden/expression-per-note.png
down help                                        # help: its three controls, and back
expect ui hint.0 == blue turn: note bend
expect ui hint.1 == blue click: tuning
expect ui hint.2 == green turn: pressure
expect ui hint.3 == white turn: bend glide
expect ui hint.4 == white click: tempo sync
up help
turn enc3 28                                     # free: a step of its grid a detent, 1 ms .. 2 s
expect ui voice.bend_glide == 95 ms
turn enc3 -60
expect ui voice.bend_glide == off                # at once
turn enc3 60
press enc3                                       # white's click: synced, as the LFO's speed (1/16 to start)
expect ui voice.page == per-note
expect ui voice.bend_glide == 1/16
turn enc3 2
expect ui voice.bend_glide == 1/4
expect screen golden/expression-bend-synced.png
press enc3                                       # free again, where it was
expect ui voice.bend_glide == 95 ms
turn enc3 -28
expect ui voice.bend_glide == 11 ms
down shift                                       # no second row: a turn does nothing
turn enc3 5
up shift
expect ui voice.note_bend == 12 st
press enc4                                       # the last page: nowhere on
expect ui voice.page == per-note
press enc1                                       # a blue click: back
expect ui voice.page == tuning
press enc1
expect ui voice.page == notes
press enc1
expect ui voice.page == envelope
expect ui voice.release == 5.0 ms

press enc4                                       # left on another page, T2 opens the envelope again
press t1
press t2
expect ui voice.page == envelope

# A sound keeps them: the second sound, never picked, starts as a factory preset, its expression at its start (E335:
# a preset is loaded whole) and is changed; the first comes back as it was left
press s2
press t1
press t2
press enc4
expect ui voice.voices == 8
turn enc1 -2
expect ui voice.voices == 6
press enc4
expect ui voice.scale == equal
turn enc4 1                                      # from equal, up: just
expect ui voice.scale == just
turn enc3 8
expect ui voice.a == 448.0 hz
press s1
press t1
press t2
press enc4
expect ui voice.voices == 5
expect ui voice.priority == lowest
down shift
expect ui voice.velocity == 70%
expect ui voice.key_times == +80%
up shift
press enc4
expect ui voice.scale == custom
expect ui voice.a == 432.0 hz
press s2
press t1
press t2
press enc4
expect ui voice.voices == 6
press enc4
expect ui voice.scale == just
expect ui voice.a == 448.0 hz
expect visible
