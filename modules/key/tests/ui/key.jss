boot seed bundled   # TODO: among the bundled set still
# The key (E348; modules/key): a note effect, chosen from the sequencers (shift + the sequencer key), that moves every
# note played into a key. Blue: the root; green: the scale (chromatic: every note as played); white: where a note
# outside the key goes (the nearest note in it, halfway going down; down; up). Its picture: an octave from c, the
# key's notes lit (the root blue, the rest green), and under each note outside it white's way ("<" or ">").
# What a note started, its note-off ends, whatever was turned meanwhile.
# Goldens: golden/key.png, key-a-minor-pent.png, looked at.

instrument synth bricks
press synth
down shift
press seq
up shift
turn enc4 4
press enc4                                      # key, on
expect ui bar.crumbs == sequencer / key
expect ui block.enc1 == c
expect ui block.enc2 == major
expect ui block.enc3 == nearest
expect ui key.notes == c d e f g a b
expect ui key.moves == .<.<..<.<.<.
expect screen golden/key.png
expect visible

# c# played in c major: c (halfway between c and d: down)
midi 90 3d 64                                   # c sharp 4 (a sharp can't be written here: it starts a comment)
wait 300ms
expect audio pitch 261.63
turn enc3 2                                     # up: a c# played now gives d
midi 80 3d 00
wait 1500ms
expect audio silent                             # the c it started ended
expect ui block.enc3 == up
expect ui key.moves == .>.>..>.>.>.
midi 90 3d 64
wait 300ms
expect audio pitch 293.66
midi 80 3d 00
wait 1500ms

# a minor pentatonic: a c d e g; f played, down: e
turn enc1 9
turn enc2 10
turn enc3 -1
expect ui block.enc1 == a
expect ui block.enc2 == minor pent
expect ui block.enc3 == down
expect ui key.notes == c d e g a
expect screen golden/key-a-minor-pent.png
down f4                                         # f: down to e
wait 300ms
expect audio pitch 329.63
up f4
wait 1500ms
expect audio silent

# chromatic: every note as played
turn enc2 2
expect ui block.enc2 == chromatic
expect ui key.moves == ............
midi 90 3d 64
wait 300ms
expect audio pitch 277.18
midi 80 3d 00
down help
expect ui help == sequencer / key
up help
