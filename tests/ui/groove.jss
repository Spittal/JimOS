# The song's groove (the owner, 2026-12-05; ADR 0014): set on the tempo page, kept by the core, played by every
# sequencer. Orange turns the amount (the middle none, right the groove, left its opposite), shift + orange picks the
# groove. The page draws the core's table: a mark a sixteenth, moved by its timing, as tall as its velocity.

press tempo
expect ui metronome.groove == none
expect ui metronome.groove_type == swing 16
turn enc4 30                      # orange: swing 16 at +60, the "e" and "a" late
wait 100ms
expect ui metronome.groove == +60
expect screen golden/groove-swing.png

# shift + orange: the groove; the amount stays
down shift
turn enc4 3                       # accent: velocity only
up shift
wait 100ms
expect ui metronome.groove_type == accent
expect ui metronome.groove == +60
press play
wait 2030ms                       # the bar's first beat: its tile lit, the tempo flashing
expect ui metronome.beat == 1
expect ui metronome.click == click on
expect screen golden/groove-accent-playing.png
press stop

# left of the middle: the opposite feel (accent: the weak sixteenths strong)
turn enc4 -60
wait 100ms
expect ui metronome.groove == -60

# white all the way down: the click off
turn enc3 -100
wait 100ms
expect ui metronome.level == off
expect ui metronome.click == click off

# the groove is the song's: it stays when the page is left
press synth
press tempo
expect ui metronome.groove == -60
expect ui metronome.groove_type == accent
