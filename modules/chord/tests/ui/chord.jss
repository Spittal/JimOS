boot seed bundled   # TODO: among the bundled set still
# The chord (E347; modules/chord): a note effect, chosen from the sequencers (shift + the sequencer key). Each note
# played sounds with up to six added, each at its own interval and its own share of the note's velocity. Its page is
# the kit's blocks under its picture: the chord on a line of pitch, the note played white in the middle, each added
# note a bar at its interval as tall as its velocity, in its encoder's colour (the other page's notes faded).
# First page: blue to orange turn notes 1-4's intervals, with shift their velocities; an orange click goes to notes
# 5-6 (blue and green), a blue click back. What a note started, its note-off ends, whatever was turned meanwhile.
# Goldens: golden/chord.png, chord-shift.png, chord-page2.png, looked at.

instrument synth gears
press synth
down shift
press seq                                       # the sequencers
up shift
turn enc4 3
press enc4                                      # chord, on
expect ui bar.crumbs == sequencer / chord
expect ui label.enc1 == interval 1
expect ui block.enc1 == +4                      # a major triad to start
expect ui block.enc2 == +7
expect ui block.enc3 == off
expect ui chord.notes == +4 +7
expect ui chord.page == 1-4
expect screen golden/chord.png
expect visible

# Played: the triad sounds; turned while held, the note-off still ends what the note-on started
down c4
wait 200ms
expect audio active
turn enc1 8                                     # +12 now: the next note's
turn enc3 -5                                    # a fifth below, the next note's
up c4
wait 1500ms
expect audio silent                             # c, e and g ended: none left sounding

# Shift: the velocities
turn enc4 -12                                   # note 4 an octave below
down shift
expect ui blocks == shift
expect ui block.shift.enc1 == 100%
turn enc2 -40
turn enc4 -75
expect ui block.shift.enc2 == 60%
expect ui block.shift.enc4 == 25%
up shift
expect ui chord.notes == +12 +7 -5 -12
expect ui chord.note4 == -12 25%

# The second page: notes 5 and 6 on blue and green, white and orange unused
press enc4
expect ui chord.page == 5-6
expect ui label.enc1 == interval 5
expect no ui block.enc3.label
turn enc1 14
turn enc2 -9
down shift
turn enc1 -50
up shift
expect ui chord.note5 == +14 50%
expect ui chord.note6 == -9 100%
expect screen golden/chord-page2.png
down help
expect ui help == sequencer / chord
up help
press enc1                                      # a blue click: back
expect ui chord.page == 1-4

# Two chords sharing notes, released in turn: nothing left sounding
down c4
down g4
wait 200ms
up c4
wait 100ms
expect audio active                             # g's chord still held
up g4
wait 1500ms
expect audio silent

# The page opened again: the first page
press enc4
expect ui chord.page == 5-6
press synth
press seq
expect ui chord.page == 1-4
expect ui chord.note1 == +12 100%               # the values kept
