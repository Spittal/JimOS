# Per-note expression (E314): an MPE controller's stream over USB MIDI, as jim/module.h's midi service says the core
# takes it. A plain stream plays as ever; once the controller declares a lower zone, each member channel is one note
# with its own bend and pressure. bricks is the instrument that plays them (the shared voices, jim/dsp/voice.h). The
# expression page shows and sets the two settings they play by (E325).
# Run: jimos test. No golden: the sound is measured (expect audio pitch, expect audio peak).

press synth
down shift
press t1                                         # the engines (E335): bricks, the expression as it is
up shift
turn enc4 1
expect ui list.selected == bricks
press enc4
expect log engine: bricks
turn enc2 -100                                   # depth 0: no modulation, its carriers plain sines (a clean pitch)

# A plain stream: a note, and the pitch bend bends the whole instrument by the expression's bend range (2 semitones)
midi 90 3c 64
wait 300ms
expect audio pitch 261.6                         # middle C
midi e0 7f 7f
wait 300ms
expect audio pitch 293.6                         # D: the channel's bend, all the way up
midi e0 00 40
midi a0 3c 00                                    # poly pressure for that note: none of it
wait 300ms
expect audio pitch 261.6
expect audio peak < 400
midi a0 3c 7f                                    # all of it: 12 dB more
wait 300ms
expect audio peak > 700
midi 80 3c 00
wait 1500ms
expect audio silent

# The controller declares an MPE lower zone of 15 member channels (registered parameter 6 on channel 1)
midi b0 65 00
midi b0 64 06
midi b0 06 0f

# Two notes of the same pitch, on member channels 2 and 3: two notes, bent apart
midi 91 3c 64
midi 92 3c 64
wait 300ms
expect audio pitch 261.6
midi e2 00 50                                    # channel 3's note up an octave (a quarter of the 48 semitones)
wait 300ms
midi 81 3c 40                                    # channel 2's note off: its own, by its id; the bent one sounds on
wait 1500ms
expect audio pitch 523.3                         # the C above: channel 3's note alone, bent
midi e2 00 30                                    # and down an octave below where it was struck
wait 300ms
expect audio pitch 130.8
midi 82 3c 00
wait 1500ms
expect audio silent

# The next note on channel 3 starts where the hand is: still bent down an octave
midi 92 3c 64
wait 200ms
expect audio pitch 130.8
midi 82 3c 00
midi e2 00 40
wait 1500ms
expect audio silent

# Pressure swells one note: channel 2's pressure is its note's level, from a quarter at none to all of it at full
midi d1 00
midi 91 40 64
wait 300ms
expect audio pitch 329.6                         # E
expect audio peak < 400
midi d1 7f
wait 300ms
expect audio peak > 700
midi d1 00
wait 300ms
expect audio peak < 400
midi 81 40 00
wait 1500ms
expect audio silent

# The controller sets the notes' bend range (registered parameter 0 on a member channel): 12 semitones
midi b1 65 00
midi b1 64 00
midi b1 06 0c
wait 100ms
midi e1 7f 7f
midi 91 3c 64
wait 300ms
expect audio pitch 523.2                         # all the way up: an octave now
midi 81 3c 00
midi e1 00 40

# The zone ends (no member channels): a plain stream again, channel 2 a channel like any other
midi b0 65 00
midi b0 64 06
midi b0 06 00
wait 1500ms
midi 91 3c 64
midi e1 7f 7f                                    # the instrument's bend again: 2 semitones
wait 300ms
expect audio pitch 293.6
midi 81 3c 00
midi e1 00 40
wait 1500ms
expect audio silent

# The expression page's per-note page (E325) shows the two settings the controller sets, and changes them
midi b0 65 00                                    # a lower zone again: its message sets a note's bend to 48
midi b0 64 06
midi b0 06 0f
wait 100ms
press t2
press enc4
press enc4
press enc4
expect ui voice.page == per-note
expect ui voice.note_bend == 48 st
expect ui voice.pressure == level
turn enc1 -24                                    # 24 semitones: a note bent all the way up is two octaves higher
expect ui voice.note_bend == 24 st
midi e1 7f 7f
midi 91 3c 64
wait 300ms
expect audio pitch 1046.5
midi 81 3c 00
midi e1 00 40
wait 1500ms
turn enc2 -1                                     # pressure off: a note unpressed plays at its whole level
expect ui voice.pressure == off
midi d1 00
midi 91 40 64
wait 300ms
expect audio peak > 700
midi 81 40 00
wait 1500ms
expect audio silent
