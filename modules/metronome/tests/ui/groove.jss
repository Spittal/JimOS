# The song's groove (the owner, 2026-12-05; ADR 0014): set on the tempo page, kept by the core, played by every
# sequencer. White turns the amount (the middle none, right the groove, left its opposite), shift + white picks the
# groove (the owner, 2026-12-07: white groove, orange the click). The page draws the core's table: a mark a sixteenth, moved by its timing, as tall as its velocity.

press tempo
expect ui metronome.groove == none
expect ui metronome.groove_type == swing 16
turn enc3 30                      # white: swing 16 at +60, the "e" and "a" late
wait 100ms
expect ui metronome.groove == +60
expect screen golden/groove-swing.png

# shift + white: the groove; the amount stays
down shift
turn enc3 3                       # accent: velocity only
up shift
wait 100ms
expect ui metronome.groove_type == accent
expect ui metronome.groove == +60
press play
wait 1700ms                       # a bar's first beat (the test tape's transport): its tile lit, the tempo flashing
expect ui metronome.beat == 1
expect ui metronome.click == click on
expect screen golden/groove-accent-playing.png
press stop

# left of the middle: the opposite feel (accent: the weak sixteenths strong)
turn enc3 -60
wait 100ms
expect ui metronome.groove == -60

# orange pressed: the click off, its level kept; pressed again, on
press enc4
wait 100ms
expect ui metronome.level == off
expect ui metronome.click == click off
press enc4
wait 100ms
expect ui metronome.level == 49%
expect ui metronome.click == click: play

# orange all the way down: the click off
turn enc4 -100
wait 100ms
expect ui metronome.level == off
expect ui metronome.click == click off

# the groove is the song's: it stays when the page is left
press synth
press tempo
expect ui metronome.groove == -60
expect ui metronome.groove_type == accent
