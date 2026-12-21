# Renaming and overwriting a user's preset (issue #85; the owner, 2026-12-20: green click renames, white click
# overwrites). On a user's preset a green click asks for a new name (the text entry, E355, prefilled with its own); an
# orange click renames it (the file read, its NAME changed, written under the new name, the old file removed), a blue
# click cancels. A white click asks "overwrite <name>?" (the delete pop-up's look) and an orange click writes the sound
# the browser opened with into it, as "save new preset" saves; only in that sound's engine's column, as saving. Built-in
# presets do neither. Run: jimos test. Golden: golden/presets-overwrite-confirm.png, looked at.

boot seed tests                             # the core's test modules (tests/modules): the synth tone
press synth
turn enc1 10                                # level 70 -> 80
down shift
press s1
up shift
press enc4
turn enc4 10
expect ui right.selected == save new preset
press enc4
press enc4
expect log saved TONE 01
press enc4                                  # kept: level 80
expect ui encoder.enc1 == 80

# Overwrite: the sound edited again, the browser opened on its preset, a white click asks
turn enc1 5                                 # 80 -> 85
down shift
press s1
up shift
expect ui right.selected == TONE 01
down help
expect ui hint.1 == green click: rename it
expect ui hint.2 == white click: overwrite it
expect ui hint.4 == orange click: keep it | shift: delete it
expect ui hint.6 == overwrite: with the sound you opened with
up help
press enc3
expect ui confirm == overwrite TONE 01?
expect screen golden/presets-overwrite-confirm.png
press c4                                    # any other key: not overwritten
expect no ui confirm
press enc3
press enc4                                  # orange click: overwritten
expect log overwrote TONE 01
expect ui right.selected == TONE 01
expect ui right.current == TONE 01
turn enc4 -1                                # a built-in one plays
turn enc4 1                                 # and the preset again: the sound as overwritten
expect log loaded tone / TONE 01
press enc4
expect ui encoder.enc1 == 85
expect ui bar.crumbs == synth / tone: TONE 01

# Built-in presets: green and white clicks do nothing, and help offers neither
down shift
press s1
up shift
turn enc4 -1
expect ui right.selected != TONE 01
press enc2
expect no ui text
press enc3
expect no ui confirm
down help
expect ui hint.1 == orange turn: scroll presets
up help

# Rename: a green click, the name prefilled; "BASS" typed over it
turn enc4 1
expect ui right.selected == TONE 01
press enc2
expect ui text.title == rename the preset
expect ui text == TONE 01
down help
expect ui help == rename / name
expect ui hint.3 == orange click: rename it
up help
down shift
press left
press left
press left
press left
press left
press left
press left
up shift
expect ui text.cursor == 0
turn enc1 2
press right
turn enc1 1
press right
turn enc1 19
press right
turn enc1 19
expect ui text == BASS
press enc4
expect log renamed TONE 01 / BASS
expect store sounds/synth/test.tone/bass.jsnd
expect no store sounds/synth/test.tone/tone 01.jsnd
expect ui right.selected == BASS
expect ui right.user == yes
expect ui right.current == BASS             # the sound in play is from it, by its new name
press enc4
expect ui bar.crumbs == synth / tone: BASS
expect ui encoder.enc1 == 85                # the sound unchanged

# Read anew from the store: the name inside the file
down shift
press s1
up shift
press enc1
press enc4
expect ui right.selected == BASS

# A name another preset has gets " 02", as when saving
turn enc4 10
expect ui right.selected == save new preset
press enc4
expect ui text == TONE 01
press enc4
expect log saved TONE 01
expect ui right.selected == TONE 01
press enc2
down shift
press left
press left
press left
press left
press left
press left
press left
up shift
turn enc1 2
press right
turn enc1 1
press right
turn enc1 19
press right
turn enc1 19
press enc4
expect log renamed TONE 01 / BASS 02
expect store sounds/synth/test.tone/bass 02.jsnd
expect no store sounds/synth/test.tone/tone 01.jsnd

# A blue click cancels: nothing renamed
expect ui right.selected == BASS 02
press enc2
expect ui text == BASS 02
press enc1
expect no ui text
expect ui right.selected == BASS 02
expect store sounds/synth/test.tone/bass 02.jsnd
