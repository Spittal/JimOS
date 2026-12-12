boot seed bundled   # TODO: among the bundled set still
# The expression page's per-note page (E325; once the end of mpe.jss, whose core part runs on the core's test
# modules now): it shows the two settings an MPE controller sets, and changes them. bricks plays the notes.
# Run: jimos test. No golden: the sound is measured.
press synth
down shift
press t1                                         # the engines (E335): bricks, the expression as it is
up shift
turn enc4 1
expect ui list.selected == bricks
press enc4
expect log engine: bricks
turn enc2 -100                                   # depth 0: no modulation, its carriers plain sines (a clean pitch)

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
