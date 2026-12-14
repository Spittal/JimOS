# The sound browser (docs/further-reading/plans/m5-presets.md; the owner, 2026-12-02): two columns, the channel's engines then the
# highlighted engine's presets. Orange scrolls the column the cursor is in, as every list (the owner, 2026-12-03:
# blue and green no longer scroll it; nothing loads while scrolling the engines, each preset plays as it is
# highlighted), and its click enters the presets or keeps one; a blue click goes back, and from the engines out,
# keeping what was loaded last. Shift + a number key opens it on
# that sound (E335: shift + T1 is the engines alone). Run: jimos test. Goldens: golden/presets-*.png, looked at before committing.

boot seed tests                             # the core's test modules (tests/modules): the synths tone and tone 2
press synth

# Shift + 1: the browser, on the engines (the sound came from no preset yet)
down shift
press s1
up shift
expect ui columns.active == left
expect ui left.selected == tone
expect ui left.rows == 2                    # tone, tone 2
expect ui left.1 == tone 2
expect ui right.rows == 5                   # init, its three factory presets, save new preset
expect ui right.0 == init
expect no ui right.current                  # nothing came from a preset yet
expect ui bar.crumbs == synth / sound 1 / tone
expect ui bar.back == blue
expect visible
expect screen golden/presets-engines.png
down help
expect ui help == sound / tone
expect ui hint.0 == blue click: back
expect ui hint.1 == orange turn: scroll engines
expect ui hint.2 == orange click: its presets
up help

# Orange scrolls the engines: nothing loads; blue and green turn nothing (the owner, 2026-12-03)
turn enc4 1
expect ui left.selected == tone 2
expect ui right.0 == init
expect ui right.1 == soft
turn enc1 -1
turn enc2 1
expect ui columns.active == left
expect ui left.selected == tone 2
turn enc4 -1
expect ui left.selected == tone

# An orange click on the engine in play: into its presets (nothing loads: it is playing); blue: back to the engines
press enc4
expect ui columns.active == right
expect ui right.rows == 5
expect no log loaded tone / init
press enc1

# An orange click: into tone 2's presets (another engine's: its init plays at once); orange scrolls them, each plays
turn enc4 1
expect ui left.selected == tone 2
press enc4
expect ui columns.active == right
expect log loaded tone 2 / init
turn enc4 1
expect log loaded tone 2 / soft
expect ui right.selected == soft
expect ui right.current == soft
expect ui right.user == no
turn enc4 2
expect log loaded tone 2 / low
expect ui right.current == low
press c4
expect audio active
up c4
expect screen golden/presets-preset.png
down help
expect ui help == tone 2 / low
expect ui hint.0 == blue click: engines
expect ui hint.1 == orange turn: scroll presets
expect ui hint.2 == orange click: keep it
expect ui hint.3 == each plays as you scroll
expect ui hint.4 == built in: can't be deleted
up help

# An orange click keeps it: back to the sound's page, its values the preset's
press enc4
expect no ui columns.active
expect ui bar.crumbs == synth / tone 2: low
expect ui label.enc1 == level
expect ui encoder.enc3 == 0                 # low: its octave
expect ui block.enc3 == down                # in words
expect screen golden/presets-kept.png

# Opening again: straight to where it came from
down shift
press s1
up shift
expect ui columns.active == right
expect ui right.selected == low

# Blue: back to the engines; tone's column: its init plays at once; then tone 2's low again
press enc1
expect ui columns.active == left
turn enc4 -1
press enc4
expect log loaded tone / init
press enc1
turn enc4 1
press enc4
expect log loaded tone 2 / init
expect ui right.current == init
turn enc4 3
expect log loaded tone 2 / low
# Blue, blue: out, keeping what was loaded last (the owner: as stock)
press enc1
press enc1
expect no ui columns.active
expect ui bar.crumbs == synth / tone 2: low
expect ui label.enc1 == level

# A turn edits the sound: it still came from bell
turn enc1 3
expect ui bar.crumbs == synth / tone 2: low

# The keyboard plays while browsing; a mode key leaves
down shift
press s1
up shift
press c4
expect audio active
up c4
press drum
expect no ui columns.active
expect ui bar.mode == drum
press synth
expect ui bar.crumbs == synth / tone 2: low

# T1 leaves too; the effects stay through a preset change (a factory preset has none: it keeps the channel's)
down shift
press t3
up shift
press enc4
press enc4                                  # add the gain
expect ui bar.crumbs == synth / 1/1 gain
down shift
press s1
up shift
turn enc4 -1                                # low -> sharp
expect log loaded tone 2 / sharp
press t1
expect no ui columns.active
expect ui bar.crumbs == synth / tone 2: sharp
press t3
expect ui bar.crumbs == synth / 1/1 gain   # still there
