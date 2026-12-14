# Sounds 1-8 (docs/further-reading/plans/m5-presets.md; ADR 0009: the number keys are the shell's in synth and drum modes). Each
# channel has eight sounds; a number key picks one, keeping the one in play with its edits and its effects. A sound
# never picked starts as one of the channel's factory presets in order (sound 2 the first). Shift + a number key: that
# sound, in the browser (as stock). The breadcrumb shows the sound's number when it isn't 1. Run: jimos test.
# Goldens: golden/sounds-*.png, looked at before committing.

boot seed tests                             # the core's test modules (tests/modules): tone and tone 2, hit and hit 2
press synth
expect ui bar.crumbs == synth / tone
expect ui encoder.enc1 == 70                # blue: tone's level
press s2                                    # sound 2: never picked, so the channel's first factory preset
expect log sound 2
expect ui bar.crumbs == synth / 2 tone: soft
expect ui encoder.enc1 == 30                # soft: its level
turn enc1 1                                 # edited
expect ui encoder.enc1 == 31
expect screen golden/sounds-2.png
press s1                                    # back to sound 1, as it was
expect ui bar.crumbs == synth / tone
expect ui encoder.enc1 == 70
press s2                                    # sound 2 kept its edit
expect ui bar.crumbs == synth / 2 tone: soft
expect ui encoder.enc1 == 31
press s5                                    # sound 5: the fourth preset of the channel's, the next instrument's first
expect ui bar.crumbs == synth / 5 tone 2: soft

# Each sound keeps its own effects
press s2
down shift
press t3
up shift
press enc4
press enc4                                  # a gain on sound 2
expect ui bar.crumbs == synth / 1/1 gain
press t1
press s1
press t3
expect ui effects == no effects             # sound 1 has none
press t1
press s2
press t3
expect ui bar.crumbs == synth / 1/1 gain   # sound 2's is back
press t1

# Shift + a number key: that sound, in the browser
down shift
press s5
up shift
expect ui bar.crumbs == synth / sound 5 / tone 2
expect ui right.current == soft
expect screen golden/sounds-browser.png
press s2                                    # a number key while browsing: the browser follows
expect ui bar.crumbs == synth / sound 2 / tone
expect ui right.current == soft
press enc1
press enc1
expect ui bar.crumbs == synth / 2 tone: soft

# Drum mode has its own eight
press drum
expect ui bar.crumbs == drum / hit
press s2
expect ui bar.crumbs == drum / 2 hit: short
press s4
expect ui bar.crumbs == drum / 4 hit 2: short
expect ui encoder.enc2 == 0                 # short: its length
press synth                                 # the synth's sound is where it was
expect ui bar.crumbs == synth / 2 tone: soft
