# Text entry (E355; the owner, 2026-12-10): the UI kit's jim_ui_text, first used to name a preset as it is saved. A
# flashing cursor; left and right move it; blue turned chooses a capital (then the digits) at the cursor, green a
# small letter (then - and _); right commits the letter being chosen and moves on, and at the end makes a space;
# shift + left deletes, shift + right inserts a space (the endless sequencer's own pair); an orange click finishes, a
# blue click cancels. Run: jimos test. Golden: golden/text-entry*.png, looked at.

press synth
down shift
press s1
up shift
press enc4                                  # gears' presets
turn enc4 10                                # down to "save new preset"
press enc4                                  # a name is asked for, the automatic one first
expect no ui columns.active
expect ui text.title == name the new preset
expect ui text == gears 01
expect ui text.cursor == 8                  # after its last letter
expect ui text.choosing == none
expect ui text.lit == yes
expect ui bar.back == blue
expect visible
wait 600ms
expect ui text.lit == no                    # the cursor flashes

# The keyboard still plays (hear what you are naming); the arrows are the entry's, not the octave's
press c4
expect audio active
press left
expect ui text.cursor == 7
expect ui text.lit == yes                   # lit again at each key
press right
expect ui text.cursor == 8

# Shift + left deletes back to nothing; once empty, an orange click does nothing
down shift
press left
press left
press left
press left
press left
press left
press left
press left
press left
up shift
expect ui text.cursor == 0
press enc4
expect ui text.title == name the new preset

# "Warm Pad": blue for the capitals, green for the small letters, right to commit each, right at the end a space
turn enc1 23                                # A .. W
expect ui text == W
expect ui text.choosing == blue
press right
turn enc2 1
press right
turn enc2 18
press right
turn enc2 13
expect ui text == Warm
press right
press right                                 # at the end: a space
turn enc1 16
press right
turn enc2 1
press right
turn enc2 4
expect ui text == Warm Pad
expect ui text.cursor == 7
expect ui text.choosing == green
expect screen golden/text-entry.png

# Fixing a letter: back along, blue on a small letter lands on its capital first, green brings it back
press left
turn enc1 1
expect ui text == Warm PAd
turn enc2 1
expect ui text == Warm Pad
down help
expect ui help == save / name
expect ui hint.0 == blue turn: capitals, digits
expect ui hint.1 == blue click: cancel
expect ui hint.2 == green turn: small letters
expect ui hint.3 == orange click: save it
expect ui hint.4 == left: move left | shift: delete
expect ui hint.5 == right: next or space | shift: insert space
expect screen golden/text-entry-help.png
up help

# An orange click saves under the name: its capitals kept inside, the file in small letters
press enc4
expect log saved Warm Pad
expect store sounds/synth/org.jimos.gears/warm pad.jsnd
expect ui right.selected == Warm Pad
expect ui right.current == Warm Pad
expect ui right.user == yes

# Read anew from the store (back to the engines and in again): the name inside the file, capitals and all
press enc1
press enc4
expect ui right.1 == Warm Pad

# The same name again: " 02" added, as the store's file would be the same
turn enc4 1
expect ui right.selected == save new preset
press enc4
expect ui text == gears 01
down shift
press left
press left
press left
press left
press left
press left
press left
press left
up shift
turn enc1 23
press right
turn enc2 1
press right
turn enc2 18
press right
turn enc2 13
press right
press right
turn enc1 16
press right
turn enc2 1
press right
turn enc2 4
expect ui text == Warm Pad
press enc4
expect log saved Warm Pad 02
expect store sounds/synth/org.jimos.gears/warm pad 02.jsnd

# A blue click cancels: nothing saved, back to the list
turn enc4 5                                 # the last row ("warm pad 02" sorts before "warm pad")
press enc4
expect ui text == gears 01
press enc1
expect no ui text
expect ui right.selected == save new preset
expect no store sounds/synth/org.jimos.gears/gears 01.jsnd
