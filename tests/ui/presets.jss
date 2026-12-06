# The sound browser (docs/plans/m5-presets.md; the owner, 2026-12-02): two columns, the channel's engines then the
# highlighted engine's presets. Orange scrolls the column the cursor is in, as every list (the owner, 2026-12-03:
# blue and green no longer scroll it; nothing loads while scrolling the engines, each preset plays as it is
# highlighted), and its click enters the presets or keeps one; a blue click goes back, and from the engines out,
# keeping what was loaded last. Shift + T1 opens it. Run: jimos test. Goldens: golden/presets-*.png, looked at before committing.

# Gears draws its own screen (E157); this session reads the synth page's encoder bars: the simple view (settings)
down shift
press help
up shift
turn enc4 1                                 # force simple synth view
turn enc3 1                                 # on
press synth

# Shift + T1: the browser, on the engines (the sound came from no preset yet)
down shift
press t1
up shift
expect ui columns.active == left
expect ui left.selected == gears
expect ui left.rows == 3
expect ui left.1 == sine
expect ui right.rows == 12                  # init, gears' ten presets, save new preset (gears is in play)
expect ui right.0 == init
expect no ui right.current                  # nothing came from a preset yet
expect ui bar.crumbs == synth / sound 1 / gears
expect ui bar.back == blue
expect visible
expect screen golden/presets-engines.png
down help
expect ui help == sound / gears
expect ui hint.0 == blue click: back
expect ui hint.1 == orange turn: scroll engines
expect ui hint.2 == orange click: its presets
up help

# Orange scrolls the engines: nothing loads; blue and green turn nothing (the owner, 2026-12-03)
turn enc4 1
expect ui left.selected == sine
expect ui right.0 == init
expect ui right.1 == bell
turn enc1 -1
turn enc2 1
expect ui columns.active == left
expect ui left.selected == sine
turn enc4 -1
expect ui left.selected == gears

# An orange click: into gears' presets; orange scrolls them, each one plays
press enc4
expect ui columns.active == right
turn enc4 1
expect log loaded gears / bass
expect ui right.selected == bass
expect ui right.current == bass
expect ui right.user == no
turn enc4 2
expect log loaded gears / pad
expect ui right.current == pad
press c4
expect audio active
up c4
expect screen golden/presets-gears-pad.png
down help
expect ui help == gears / pad
expect ui hint.0 == blue click: engines
expect ui hint.1 == orange turn: scroll presets
expect ui hint.2 == orange click: keep it
expect ui hint.3 == each plays as you scroll
expect ui hint.4 == built in: can't be deleted
expect screen golden/presets-help.png
up help

# An orange click keeps it: back to the sound's page, its values the preset's
press enc4
expect no ui columns.active
expect ui bar.crumbs == synth / gears: pad
expect ui label.enc1 == cutoff
expect ui encoder.enc1 == 55                # pad: cutoff 18000 of 32767
expect ui encoder.enc2 == 18                # resonance 6000
expect screen golden/presets-kept.png

# Opening again: straight to where it came from
down shift
press t1
up shift
expect ui columns.active == right
expect ui right.selected == pad

# Blue: back to the engines; another engine's presets: its init plays at once
press enc1
expect ui columns.active == left
turn enc4 1
press enc4
expect log loaded sine / init
expect ui right.current == init
turn enc4 3
expect log loaded sine / organ
# Blue, blue: out, keeping what was loaded last (the owner: as stock)
press enc1
press enc1
expect no ui columns.active
expect ui bar.crumbs == synth / sine: organ
expect ui label.enc1 == level

# A turn edits the sound: it still came from organ
turn enc1 3
expect ui bar.crumbs == synth / sine: organ

# The keyboard plays while browsing; a mode key leaves
down shift
press t1
up shift
press c4
expect audio active
up c4
press drum
expect no ui columns.active
expect ui bar.mode == drum
press synth
expect ui bar.crumbs == synth / sine: organ

# T1 leaves too; the effects stay through a preset change (a factory preset has none: it keeps the channel's)
down shift
press t3
up shift
press enc4
press enc4                                  # add the drive
expect ui bar.crumbs == synth / 1/1 drive
down shift
press t1
up shift
turn enc4 -1                                # organ -> soft keys
expect log loaded sine / soft keys
press t1
expect no ui columns.active
expect ui bar.crumbs == synth / sine: soft keys
press t3
expect ui bar.crumbs == synth / 1/1 drive   # still there
