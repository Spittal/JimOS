# Saving and deleting presets (docs/plans/m5-presets.md; the owner: save new and delete, automatic names). The
# presets column ends with "save new preset" for the engine in play; an orange click there saves the sound as it was
# when the browser opened (auditioning on the way doesn't change what is saved), named "<engine> NN", into the store
# (sounds/synth/<module id>/<name>.jsnd), and it plays again. A user's preset is marked; shift + orange click asks to
# delete it (a pop-up, as the effects list's). Run: jimos test. Goldens: golden/presets-save-*.png, looked at.

turn enc1 10                                # the sound edited: cutoff 43 -> 53
expect ui encoder.enc1 == 53
down shift
press t1
up shift
press enc4                                  # sub's presets: init highlighted, nothing loads (sub is in play)
turn enc4 1                                 # bass plays: the edit is gone from the channel for now
expect log loaded sub / bass
turn enc4 7                                 # down to the last row
expect ui right.selected == save new preset
down help
expect ui hint.2 == orange click: save it
expect ui hint.3 == saves the sound you opened with
up help
press enc4
expect log saved sub 01
expect store sounds/synth/org.jimos.sub/sub 01.jsnd
expect ui right.selected == sub 01          # highlighted, marked as the user's, and in play
expect ui right.user == yes
expect ui right.current == sub 01
expect screen golden/presets-save-saved.png
press enc4                                  # keep it: the edit is back
expect ui bar.crumbs == synth / sub: sub 01
expect ui encoder.enc1 == 53

# Saving again: the next free number
down shift
press t1
up shift
expect ui right.selected == sub 01
turn enc4 1
expect ui right.selected == save new preset
press enc4
expect log saved sub 02
expect store sounds/synth/org.jimos.sub/sub 02.jsnd
expect ui right.rows == 11                  # init, seven, two of the user's, save

# Delete: shift + orange click, a pop-up; any other key keeps it
turn enc4 -1
expect ui right.selected == sub 01
down help
expect ui hint.2 == orange click: keep it | shift: delete it
up help
down shift
press enc4
up shift
expect ui confirm == delete sub 01?
expect screen golden/presets-save-confirm.png
press c4                                    # any other key: kept
expect no ui confirm
expect store sounds/synth/org.jimos.sub/sub 01.jsnd
down shift
press enc4
up shift
press enc4                                  # orange click: deleted
expect log deleted sub 01
expect no store sounds/synth/org.jimos.sub/sub 01.jsnd
expect ui right.rows == 10
expect ui right.selected == sub 02

# A factory preset can't be deleted: shift + orange click does nothing
turn enc4 -2                                # bright
down shift
press enc4
up shift
expect no ui confirm

# A preset in the store before (store put): listed, and it loads
store put data/sub-warm.jsnd sounds/synth/org.jimos.sub/warm.jsnd
press enc1                                  # back to the engines, and in again: the list is read anew
press enc4
turn enc4 20
turn enc4 -1
expect ui right.selected == warm
turn enc4 -1
turn enc4 1
expect log loaded sub / warm
press enc4
expect ui bar.crumbs == synth / sub: warm
expect ui encoder.enc1 == 53                # the file's: cutoff 53, env 29
expect ui encoder.enc3 == 29
