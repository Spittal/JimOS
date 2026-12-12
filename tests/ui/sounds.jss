# Sounds 1-8 (docs/plans/m5-presets.md; ADR 0009: the number keys are the shell's in synth and drum modes). Each
# channel has eight sounds; a number key picks one, keeping the one in play with its edits and its effects. A sound
# never picked starts as one of the channel's factory presets in order (sound 2 the first). Shift + a number key: that
# sound, in the browser (as stock). The breadcrumb shows the sound's number when it isn't 1. Run: jimos test.
# Goldens: golden/sounds-*.png, looked at before committing.

# Gears draws its own screen (E157); this session reads the synth page's encoder bars: the simple view (settings)
down shift
press help
up shift
turn enc4 1                                 # force simple synth view
turn enc3 1                                 # on
press synth

expect ui bar.crumbs == synth / gears
expect ui encoder.enc1 == 33                # blue: gears' shape, the saw
press s2                                    # sound 2: never picked, so the channel's first factory preset (gears has none: bricks')
expect log sound 2
expect ui bar.crumbs == synth / 2 bricks: tower
expect ui encoder.enc1 == 0                 # tower: algorithm 0
turn enc1 1                                 # edited
expect ui encoder.enc1 == 20
expect screen golden/sounds-2.png
press s1                                    # back to sound 1, as it was
expect ui bar.crumbs == synth / gears
expect ui encoder.enc1 == 33
press s2                                    # sound 2 kept its edit
expect ui bar.crumbs == synth / 2 bricks: tower
expect ui encoder.enc1 == 20
press s5                                    # sound 5: the fourth preset
expect ui bar.crumbs == synth / 5 bricks: bass

# Each sound keeps its own effects
press s2
down shift
press t3
up shift
press enc4
press enc4                                  # a drive on sound 2
expect ui bar.crumbs == synth / 1/1 drive
press t1
press s1
press t3
expect ui effects == no effects             # sound 1 has none
press t1
press s2
press t3
expect ui bar.crumbs == synth / 1/1 drive   # sound 2's is back
press t1

# Shift + a number key: that sound, in the browser
down shift
press s5
up shift
expect ui bar.crumbs == synth / sound 5 / bricks
expect ui right.current == bass
expect screen golden/sounds-browser.png
press s2                                    # a number key while browsing: the browser follows
expect ui bar.crumbs == synth / sound 2 / bricks
expect ui right.current == tower
press enc1
press enc1
expect ui bar.crumbs == synth / 2 bricks: tower

# Drum mode has its own eight: kits (the simple view off again: the drum synth draws its own screen)
down shift
press help
up shift
turn enc3 -1                                # the settings page kept its row: force simple synth view, off
press drum
expect ui bar.crumbs == drum / drumsynth
press s2
expect ui bar.crumbs == drum / 2 drumsynth: standard
press s4
expect ui bar.crumbs == drum / 4 drumsynth: boomy
press f3
expect ui drumsynth.pitch == 42 hz
press synth                                 # the synth's sound is where it was
expect ui bar.crumbs == synth / 2 bricks: tower
