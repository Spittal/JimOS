# Saving a preset by holding a sound's number key (the guide v2.2, 5.8 "saving a sound" and 6.7; the owner,
# 2026-12-20: a preset, not an audio snapshot; the octave's pop-up saying "saving preset" and counting 3 2 1). Held half
# a second, the pop-up shows 3, then 2 and 1 a second each; when the count runs out the sound in play is saved as a new
# preset of its engine, named by the date and time (month, day, hours, minutes), or the engine's automatic name when
# the clock was never set, and the bar says so. Let go before: nothing saved, the pop-up gone. Shift + a number key is
# the browser: no count. Run: jimos test. Golden: golden/sounds-hold-save.png, looked at.

boot seed tests                             # the core's test modules (tests/modules): the synth tone
clock 2026-12-20 19:41:00
press synth
turn enc1 10                                # level 70 -> 80

# A tap: no pop-up
down s1
wait 300ms
expect no ui popup.label
up s1

# Held: the pop-up counts down; let go at 2: nothing saved, the pop-up gone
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
expect no log sound: saved
expect no store sounds/synth/test.tone/1220 1941.jsnd

# Held through 3 2 1: saved, named by the date and time; the pop-up closes and the bar says so
down s1
wait 700ms
expect ui saving == 3
wait 1s
expect ui saving == 2
wait 1s
expect ui saving == 1
expect no log sound: saved
wait 1s
expect log saved 1220 1941
expect store sounds/synth/test.tone/1220 1941.jsnd
expect no ui popup.label
expect ui bar.status == saved 1220 1941
expect ui bar.crumbs == synth / tone: 1220 1941   # and the sound in play is from it
up s1
expect ui bar.status == saved 1220 1941     # the word stays a while after the key is let go

# Again in the same minute: " 02" on
down s1
wait 4s
up s1
expect log saved 1220 1941 02
expect store sounds/synth/test.tone/1220 1941 02.jsnd

# In the browser: the user's presets, the sound in play from the last one
down shift
press s1
up shift
expect ui right.current == 1220 1941 02
expect ui right.user == yes
press enc1
press enc1

# Another sound's key: that sound is picked at once and saved when held (sound 2: tone's first built-in preset)
down s2
wait 4s
up s2
expect log saved 1220 1941 03

# With shift: the browser, no count, nothing saved
down shift
down s1
wait 1s
expect no ui popup.label
wait 3s
up s1
up shift
expect no log saved 1220 1941 04
press enc1
press enc1

# The clock never set: the engine's automatic name
clock none
down s1
wait 4s
up s1
expect log saved TONE 01
expect store sounds/synth/test.tone/tone 01.jsnd
