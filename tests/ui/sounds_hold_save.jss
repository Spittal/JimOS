# Saving a preset by holding a sound's number key (the guide v2.2, 5.8 "saving a sound" and 6.7; the owner,
# 2026-12-20: a preset, not an audio snapshot; the octave's pop-up saying "saving preset" and counting 3 2 1, then
# straight to the naming). Held half a second, the pop-up shows 3, then 2 and 1 a second each; let go before the count
# runs out and nothing happens. When it runs out the sound in play's name is asked, as "save new preset" asks it (E355:
# the automatic name first); an orange click saves it and goes back to the page played on, the bar saying so; a blue
# click saves nothing and goes back too. Shift + a number key is the browser: no count. Run: jimos test. Golden:
# golden/sounds-hold-save.png, looked at.

boot seed tests                             # the core's test modules (tests/modules): the synth tone
press synth
turn enc1 10                                # level 70 -> 80

# A tap: no pop-up
down s1
wait 300ms
expect no ui popup.label
up s1

# Held: the pop-up counts down; let go at 2: the pop-up gone, nothing asked
down s1
wait 700ms
expect ui popup.label == saving preset
expect ui saving == 3
expect screen golden/sounds-hold-save.png
wait 1s
expect ui saving == 2
up s1
expect no ui popup.label
wait 3s
expect no ui text
expect no log sound: saved

# Held through 3 2 1: the pop-up closes and the name is asked, the automatic one first
down s1
wait 700ms
expect ui saving == 3
wait 1s
expect ui saving == 2
wait 1s
expect ui saving == 1
expect no ui text
wait 1s
expect no ui popup.label
expect ui text.title == name the new preset
expect ui text == TONE 01
up s1
expect ui text == TONE 01                   # letting go of the key changes nothing

# "BASS" typed; an orange click saves it, back on the page played on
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
expect log saved BASS
expect store sounds/synth/test.tone/bass.jsnd
expect no ui text
expect no ui columns.active                 # the browser shut: the page
expect ui encoder.enc1 == 80                # the sound as it was
expect ui bar.status == saved BASS
expect ui bar.crumbs == synth / tone: BASS  # and the sound in play is from it

# In the browser: the user's preset, in play
down shift
press s1
up shift
expect ui right.current == BASS
expect ui right.user == yes
press enc1
press enc1

# A blue click on the name: nothing saved, back on the page
down s1
wait 4s
up s1
expect ui text == TONE 01
press enc1
expect no ui text
expect no ui columns.active
expect no store sounds/synth/test.tone/tone 01.jsnd

# Another sound's key: that sound is picked at once, and its name asked when held (sound 2: tone's first built-in)
down s2
wait 4s
up s2
expect ui text == TONE 01
press enc4
expect log saved TONE 01
expect store sounds/synth/test.tone/tone 01.jsnd

# With shift: the browser, no count, no name asked
down shift
down s1
wait 1s
expect no ui popup.label
wait 3s
up s1
up shift
expect no ui text
expect ui columns.active == right
