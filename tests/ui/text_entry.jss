# Text entry (E355; the owner, 2026-12-10): the UI kit's jim_ui_text, first used to name a preset as it is saved. A
# flashing cursor; left and right move it; blue turned chooses a letter at the cursor, green a digit (then - and _;
# names are in capitals only, E363); right commits the letter being chosen and moves on, and at the end makes a space;
# shift + left deletes, shift + right inserts a space (the endless sequencer's own pair); an orange click finishes, a
# blue click cancels. Run: jimos test. Golden: golden/text-entry*.png, looked at.

boot seed tests                             # the core's test modules (tests/modules)
press synth
down shift
press s1
up shift
press enc4                                  # tone's presets
turn enc4 10                                # down to "save new preset"
press enc4                                  # a name is asked for, the automatic one first
expect no ui columns.active
expect ui text.title == name the new preset
expect ui text == TONE 01
expect ui text.cursor == 7                  # after its last letter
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
expect ui text.cursor == 6
expect ui text.lit == yes                   # lit again at each key
press right
expect ui text.cursor == 7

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

# "WARM PAD 2": blue for the letters, right to commit each, right at the end a space, green for the digit
turn enc1 23                                # A .. W
expect ui text == W
expect ui text.choosing == blue
press right
turn enc1 1
press right
turn enc1 18
press right
turn enc1 13
expect ui text == WARM
press right
press right                                 # at the end: a space
turn enc1 16
press right
turn enc1 1
press right
turn enc1 4
press right
press right
turn enc2 3                                 # 0 1 2
expect ui text == WARM PAD 2
expect ui text.cursor == 9
expect ui text.choosing == green
expect screen golden/text-entry.png

# Fixing: shift + left takes the digit and the space; a letter back along changed and changed back
down shift
press left
press left
up shift
expect ui text == WARM PAD
press left
press left
turn enc1 1
expect ui text == WARM PBD
turn enc1 -1
expect ui text == WARM PAD
down help
expect ui help == save / name
expect ui hint.0 == blue turn: letters
expect ui hint.1 == blue click: cancel
expect ui hint.2 == green turn: digits, - and _
expect ui hint.3 == orange click: save it
expect ui hint.4 == left: move left | shift: delete
expect ui hint.5 == right: next or space | shift: insert space
expect screen golden/text-entry-help.png
up help

# An orange click saves under the name, kept inside the file; the file's own name in small letters (the store's rule)
press enc4
expect log saved WARM PAD
expect store sounds/synth/test.tone/warm pad.jsnd
expect ui right.selected == WARM PAD
expect ui right.current == WARM PAD
expect ui right.user == yes

# Read anew from the store (back to the engines and in again): the name inside the file
press enc1
press enc4
expect ui right.4 == WARM PAD                # after the three built in

# The same name again: " 02" added, as the store's file would be the same
turn enc4 1
expect ui right.selected == save new preset
press enc4
expect ui text == TONE 01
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
turn enc1 1
press right
turn enc1 18
press right
turn enc1 13
press right
press right
turn enc1 16
press right
turn enc1 1
press right
turn enc1 4
expect ui text == WARM PAD
press enc4
expect log saved WARM PAD 02
expect store sounds/synth/test.tone/warm pad 02.jsnd

# A blue click cancels: nothing saved, back to the list
turn enc4 5                                 # the last row ("warm pad 02" sorts before "warm pad")
press enc4
expect ui text == TONE 01
press enc1
expect no ui text
expect ui right.selected == save new preset
expect no store sounds/synth/test.tone/tone 01.jsnd
