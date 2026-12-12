# The sound browser (docs/plans/m5-presets.md; the owner, 2026-12-02): two columns, the channel's engines then the
# highlighted engine's presets. Orange scrolls the column the cursor is in, as every list (the owner, 2026-12-03:
# blue and green no longer scroll it; nothing loads while scrolling the engines, each preset plays as it is
# highlighted), and its click enters the presets or keeps one; a blue click goes back, and from the engines out,
# keeping what was loaded last. Shift + a number key opens it on
# that sound (E335: shift + T1 is the engines alone). Run: jimos test. Goldens: golden/presets-*.png, looked at before committing.

# Gears draws its own screen (E157); this session reads the synth page's encoder bars: the simple view (settings)
down shift
press help
up shift
turn enc4 1                                 # force simple synth view
turn enc3 1                                 # on
press synth

# Shift + 1: the browser, on the engines (the sound came from no preset yet)
down shift
press s1
up shift
expect ui columns.active == left
expect ui left.selected == gears
expect ui left.rows == 9                   # gears, bricks, sampler, belt, toad, collage, fabric, sink, hottub
expect ui left.1 == bricks
expect ui right.rows == 2                   # init, save new preset (gears is in play; no presets while prototyped)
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
expect ui left.selected == bricks
expect ui right.0 == init
expect ui right.1 == tower
turn enc1 -1
turn enc2 1
expect ui columns.active == left
expect ui left.selected == bricks
turn enc4 -1
expect ui left.selected == gears

# Gears has no presets while it's prototyped (the owner, 2026-12-06): its column is init and save
press enc4
expect ui columns.active == right
expect ui right.rows == 2
press enc1

# An orange click: into bricks' presets (another engine's: its init plays at once); orange scrolls them, each plays
turn enc4 1
expect ui left.selected == bricks
press enc4
expect ui columns.active == right
expect log loaded bricks / init
turn enc4 1
expect log loaded bricks / tower
expect ui right.selected == tower
expect ui right.current == tower
expect ui right.user == no
turn enc4 2
expect log loaded bricks / bell
expect ui right.current == bell
press c4
expect audio active
up c4
expect screen golden/presets-bricks-bell.png
down help
expect ui help == bricks / bell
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
expect ui bar.crumbs == synth / bricks: bell
expect ui label.enc1 == algorithm
expect ui encoder.enc1 == 60                # bell: algorithm 3 of 0-5
expect screen golden/presets-kept.png

# Opening again: straight to where it came from
down shift
press s1
up shift
expect ui columns.active == right
expect ui right.selected == bell

# Blue: back to the engines; gears' column: its init plays at once; then bricks' bell again
press enc1
expect ui columns.active == left
turn enc4 -1
press enc4
expect log loaded gears / init
press enc1
turn enc4 1
press enc4
expect log loaded bricks / init
expect ui right.current == init
turn enc4 3
expect log loaded bricks / bell
# Blue, blue: out, keeping what was loaded last (the owner: as stock)
press enc1
press enc1
expect no ui columns.active
expect ui bar.crumbs == synth / bricks: bell
expect ui label.enc1 == algorithm

# A turn edits the sound: it still came from bell
turn enc1 3
expect ui bar.crumbs == synth / bricks: bell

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
expect ui bar.crumbs == synth / bricks: bell

# T1 leaves too; the effects stay through a preset change (a factory preset has none: it keeps the channel's)
down shift
press t3
up shift
press enc4
press enc4                                  # add the drive
expect ui bar.crumbs == synth / 1/1 drive
down shift
press s1
up shift
turn enc4 -1                                # bell -> e.piano
expect log loaded bricks / e.piano
press t1
expect no ui columns.active
expect ui bar.crumbs == synth / bricks: e.piano
press t3
expect ui bar.crumbs == synth / 1/1 drive   # still there

# The left column lists every instrument of the channel, however many (E402: it held eight, and the ninth synth of
# the default set, hottub, could not be reached)
down shift
press s1
up shift
press enc1                                  # blue: to the engines
expect ui columns.active == left
expect ui left.rows == 9
expect ui left.selected == bricks
turn enc4 7                                 # orange scrolls the column
expect ui left.selected == hottub
turn enc4 -8
expect ui left.selected == gears
