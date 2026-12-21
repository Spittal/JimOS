# Saving a sound by holding its number key (the guide v2.2, 5.8 "saving a sound" and 6.7: "hold the corresponding
# sound key for five seconds"; the owner, 2026-12-20). The sound in play is saved as a new preset of its engine, named by
# the date and time (month, day, hours, minutes), or the engine's automatic name when the clock was never set; the bar
# says so. A shorter hold, or one with shift, saves nothing. Run: jimos test.

boot seed tests                             # the core's test modules (tests/modules): the synth tone
clock 2026-12-20 19:41:00
press synth
turn enc1 10                                # level 70 -> 80

# Held under five seconds: nothing
down s1
wait 4s
up s1
expect no log saved
expect no store sounds/synth/test.tone/1220 1941.jsnd

# Held five seconds: saved, named by the date and time, and the bar says so
down s1
wait 5s
expect log saved 1220 1941
expect store sounds/synth/test.tone/1220 1941.jsnd
expect ui bar.status == saved 1220 1941
expect ui bar.crumbs == synth / tone: 1220 1941   # and the sound in play is from it
up s1
expect ui bar.status == saved 1220 1941     # the word stays a while after the key is let go

# Again in the same minute: " 02" on
down s1
wait 5s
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
wait 5s
up s2
expect log saved 1220 1941 03

# With shift: the browser, nothing saved
down shift
down s1
wait 5s
up s1
up shift
expect no log saved 1220 1941 04
press enc1
press enc1

# The clock never set: the engine's automatic name
clock none
down s1
wait 5s
up s1
expect log saved TONE 01
expect store sounds/synth/test.tone/tone 01.jsnd
