# Saving and deleting presets (docs/plans/m5-presets.md; the owner: save new and delete, automatic names). The
# presets column ends with "save new preset" for the engine in play; an orange click there saves the sound as it was
# when the browser opened (auditioning on the way doesn't change what is saved), after asking for a name (E355: the
# text entry, prefilled with "<engine> NN"; another orange click keeps it; tests/ui/text_entry.jss types one), into
# the store (sounds/synth/<module id>/<name>.jsnd), and it plays again. A user's preset is marked; shift + orange click asks to
# delete it (a pop-up, as the effects list's). Run: jimos test. Goldens: golden/presets-save-*.png, looked at.

# Gears draws its own screen (E157); this session reads the synth page's encoder bars: the simple view (settings)
down shift
press help
up shift
turn enc4 1                                 # force simple synth view
turn enc3 1                                 # on
press synth

turn enc1 10                                # the sound edited: shape 33 -> 43 (blue)
expect ui encoder.enc1 == 43
down shift
press s1
up shift
press enc4                                  # gears' presets: init highlighted, nothing loads (gears is in play)
turn enc4 10                                # down to the last row (gears has no presets while prototyped)
expect ui right.selected == save new preset
down help
expect ui hint.2 == orange click: save it
expect ui hint.3 == saves the sound you opened with
up help
press enc4
expect ui text == gears 01                    # the name asked for, the automatic one first
press enc4
expect log saved gears 01
expect store sounds/synth/org.jimos.gears/gears 01.jsnd
expect ui right.selected == gears 01          # highlighted, marked as the user's, and in play
expect ui right.user == yes
expect ui right.current == gears 01
expect screen golden/presets-save-saved.png
press enc4                                  # keep it: the edit is back
expect ui bar.crumbs == synth / gears: gears 01
expect ui encoder.enc1 == 43

# Saving again: the next free number
down shift
press s1
up shift
expect ui right.selected == gears 01
turn enc4 1
expect ui right.selected == save new preset
press enc4
expect ui text == gears 02
press enc4
expect log saved gears 02
expect store sounds/synth/org.jimos.gears/gears 02.jsnd
expect ui right.rows == 4                   # init, two of the user's, save

# Delete: shift + orange click, a pop-up; any other key keeps it
turn enc4 -1
expect ui right.selected == gears 01
down help
expect ui hint.2 == orange click: keep it | shift: delete it
up help
down shift
press enc4
up shift
expect ui confirm == delete gears 01?
expect screen golden/presets-save-confirm.png
press c4                                    # any other key: kept
expect no ui confirm
expect store sounds/synth/org.jimos.gears/gears 01.jsnd
down shift
press enc4
up shift
press enc4                                  # orange click: deleted
expect log deleted gears 01
expect no store sounds/synth/org.jimos.gears/gears 01.jsnd
expect ui right.rows == 3
expect ui right.selected == gears 02

# A factory preset can't be deleted: shift + orange click does nothing
turn enc4 -2                                # init
down shift
press enc4
up shift
expect no ui confirm

# A preset in the store before (store put): listed, and it loads
store put data/gears-warm.jsnd sounds/synth/org.jimos.gears/warm.jsnd
press enc1                                  # back to the engines, and in again: the list is read anew
press enc4
turn enc4 20
turn enc4 -1
expect ui right.selected == warm
turn enc4 -1
turn enc4 1
expect log loaded gears / warm
press enc4
expect ui bar.crumbs == synth / gears: warm
expect ui encoder.enc1 == 53                # the file's: cutoff 53, resonance 37
expect ui encoder.enc2 == 37
