# Saving and deleting presets (issue #41; the owner: save new and delete, automatic names). The
# presets column ends with "save new preset" for the engine in play; an orange click there saves the sound as it was
# when the browser opened (auditioning on the way doesn't change what is saved), after asking for a name (E355: the
# text entry, prefilled with "<engine> NN"; another orange click keeps it; tests/ui/text_entry.jss types one), into
# the store (sounds/synth/<module id>/<name>.jsnd), and it plays again. A user's preset is marked; shift + orange click asks to
# delete it (a pop-up, as the effects list's). Run: jimos test. Goldens: golden/presets-save-*.png, looked at.

boot seed tests                             # the core's test modules (tests/modules): the synth tone
press synth
turn enc1 10                                # the sound edited: level 70 -> 80 (blue)
expect ui encoder.enc1 == 80
down shift
press s1
up shift
press enc4                                  # tone's presets: init highlighted, nothing loads (tone is in play)
turn enc4 10                                # down to the last row, each built-in preset playing on the way
expect ui right.selected == save new preset
down help
expect ui hint.2 == orange click: save it
expect ui hint.3 == saves the sound you opened with
up help
press enc4
expect ui text == TONE 01                    # the name asked for, the automatic one first
press enc4
expect log saved TONE 01
expect store sounds/synth/test.tone/tone 01.jsnd
expect ui right.selected == TONE 01          # highlighted, marked as the user's, and in play
expect ui right.user == yes
expect ui right.current == TONE 01
expect screen golden/presets-save-saved.png
press enc4                                  # keep it: the edit is back
expect ui bar.crumbs == synth / tone: TONE 01
expect ui encoder.enc1 == 80

# Saving again: the next free number
down shift
press s1
up shift
expect ui right.selected == TONE 01
turn enc4 1
expect ui right.selected == save new preset
press enc4
expect ui text == TONE 02
press enc4
expect log saved TONE 02
expect store sounds/synth/test.tone/tone 02.jsnd
expect ui right.rows == 7                   # init, the three built in, two of the user's, save

# Delete: shift + orange click, a pop-up; any other key keeps it
turn enc4 -1
expect ui right.selected == TONE 01
down help
expect ui hint.1 == green click: rename it
expect ui hint.2 == white click: overwrite it
expect ui hint.4 == orange click: keep it | shift: delete it
up help
down shift
press enc4
up shift
expect ui confirm == delete TONE 01?
expect screen golden/presets-save-confirm.png
press c4                                    # any other key: kept
expect no ui confirm
expect store sounds/synth/test.tone/tone 01.jsnd
down shift
press enc4
up shift
press enc4                                  # orange click: deleted
expect log deleted TONE 01
expect no store sounds/synth/test.tone/tone 01.jsnd
expect ui right.rows == 6
expect ui right.selected == TONE 02

# A factory preset can't be deleted: shift + orange click does nothing
turn enc4 -1                                # low, built in
down shift
press enc4
up shift
expect no ui confirm

# A preset in the store before (store put): listed, and it loads
store put data/warm.jsnd sounds/synth/test.tone/warm.jsnd
press enc1                                  # back to the engines, and in again: the list is read anew
press enc4
turn enc4 20
turn enc4 -1
expect ui right.selected == warm
turn enc4 -1
turn enc4 1
expect log loaded tone / warm
press enc4
expect ui bar.crumbs == synth / tone: warm
expect ui encoder.enc1 == 53                # the file's: level 53, the saw
expect ui block.enc2 == saw
