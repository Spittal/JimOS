# The effects list (the owner's design, E100; ADR 0008): in synth, drum and master modes T1 is the source and T3 the
# effect last shown (or the first, or "no effects"). Shift + T3 is the effects list: the chain in order, then "add new
# effect". Orange scrolls, as every list (shift: moves the effect; the owner, 2026-12-02); blue, green and white turn
# the row's listed controls, shown as bars in their colours (ABI 5); orange click opens the effect; on "add new effect" the
# list splits into two columns, the list and the effects that can be added (the owner, 2026-12-03): an orange click
# enters them, orange scrolls them, an orange click adds one, a blue click goes back to the list; shift + orange click
# deletes after a pop-up; help explains the row. The modulators (T4) work the same (m5_pages.jss). Run: jimos test.
# Goldens: golden/effects-*.png. On the core's test modules (tests/modules): two effects, gain and gain 2, each listing
# its mix on white.
boot seed tests

# Synth: no effects yet
down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
press t3
expect ui bar.crumbs == synth / no effects
expect ui effects == no effects
expect ui empty == no effects                # E104: an empty state, centred
expect ui empty.hint.0 == shift+3: effects list   # above key 3
expect visible
down help
expect ui help == synth / no effects
expect ui hint.0 == 1: sound | shift: list                # E104: keys as icons, never "shift + T3"; nothing added from here
expect ui hint.1 == 2: style | shift: list
expect ui hint.2 == 3: effects | shift: list
expect ui hint.3 == 4: mods | shift: list
up help

# Shift + T3: the list, only "add new effect" so far
down shift
press t3
up shift
expect ui bar.crumbs == synth / effects
expect ui bar.back == blue
expect ui left.rows == 1                     # on "add new effect": two columns, what can be added beside the list
expect ui left.0 == add new effect
expect ui columns.active == left
expect ui right.0 == gain
expect no ui right.press                     # the left column active: no click shown on what can be added
expect screen golden/effects-add-hover.png
down help
expect ui help == effects / add new effect # help explains the row, in icons, left to right by encoder
expect ui hint.0 == blue click: back
expect ui hint.1 == orange turn: scroll list
expect ui hint.2 == orange click: choose an effect
up help
press enc4                                  # orange click: into the effects to add
expect ui bar.crumbs == synth / add effect
expect ui columns.active == right
expect ui right.0 == gain
expect ui right.1 == gain 2
expect ui right.selected == gain
expect ui right.press == gain               # an action: orange's click shown on it (the owner, 2026-12-20)
press enc4                                  # orange click: add the gain, straight to its page
expect ui bar.crumbs == synth / 1/1 gain
expect log added gain
expect ui label.enc1 == gain
expect ui encoder.enc1 == 50
turn enc1 10
expect ui encoder.enc1 == 60
down c4
wait 200
expect audio active
up c4

# Back to the list, and add the second after it
down shift
press t3
up shift
expect ui list.rows == 2
expect ui row.0 == gain
expect ui list.selected == gain            # the list opens on the effect shown
turn enc4 1
expect ui left.selected == add new effect
press enc4
turn enc4 1
expect ui right.selected == gain 2
press enc1                                  # blue click: back to the list
expect ui bar.crumbs == synth / effects
expect ui columns.active == left
expect ui right.selected == gain 2              # where it was
press enc4
press enc4
expect ui bar.crumbs == synth / 2/2 gain 2

# T3 shows the effect last shown; T1 the sound
press t1
expect ui bar.crumbs == synth / tone
press t3
expect ui bar.crumbs == synth / 2/2 gain 2

# The list's rows show each effect's listed control as a bar; these two list their mix on white
down shift
press t3
up shift
expect ui list.selected == gain 2
expect ui list.white == 100
turn enc3 -30                               # white: its mix
expect ui list.white == 70
turn enc2 5                                 # green: it lists nothing there
expect ui list.white == 70
turn enc4 -1
expect ui list.selected == gain
turn enc3 -50                               # the first's mix
expect ui list.white == 50
down help
expect ui help == effects / gain           # the row: blue, then the bars' encoders, then orange's clicks
expect ui hint.0 == blue click: back
expect ui hint.1 == white turn: mix
expect ui hint.2 == white click: on, off   # the owner: white's click turns it off or on
expect ui hint.3 == orange turn: scroll list | shift: move it
expect ui hint.4 == orange click: open it | shift: delete it
expect visible
up help
expect screen golden/effects-list.png
press enc4                                  # orange click: open the gain
expect ui bar.crumbs == synth / 1/2 gain
expect ui encoder.enc3 == 50                # its mix, as turned on the list
expect ui encoder.enc1 == 60                # its gain, as left

# Shift + orange moves the first after the second
down shift
press t3
turn enc4 1
up shift
expect ui row.0 == gain 2
expect ui row.1 == gain
expect ui list.selected == gain
turn enc4 1
down shift
turn enc4 1                                 # not the "add" row: nothing moves
up shift
expect ui left.1 == gain

# White's click (the owner, 2026-12-03): the row's effect off, and on again; on its page too
turn enc4 -1
expect ui list.selected == gain
press enc3
expect log off: gain
expect ui list.value == off
expect screen golden/effects-off.png
press enc3
expect log on: gain
expect ui list.value == >
press enc4                                  # its page
expect ui bar.crumbs == synth / 2/2 gain
down help
expect ui hint.2 == white click: on, off
up help
press enc3
expect ui bar.crumbs == synth / 2/2 gain off
down c4
wait 200
expect audio active                         # off: its sound passes through
up c4
press enc3
expect ui bar.crumbs == synth / 2/2 gain
down shift
press t3
up shift

# Shift + orange click: the pop-up; any other key keeps it, orange click deletes
turn enc4 -2
expect ui list.selected == gain 2
down shift
press enc4
up shift
expect ui confirm == delete gain 2?
expect ui hint.0 == blue click: keep it
expect ui hint.1 == orange click: delete it
expect screen golden/effects-confirm.png
press enc1                                  # blue click: keep it
expect no ui confirm
expect ui list.rows == 3
down shift
press enc4
up shift
press enc4                                  # orange click: delete
expect ui list.rows == 2
expect ui row.0 == gain
down c4
wait 200
expect audio active
up c4

# Drum mode has its own chain; the master too (the mixer key)
press drum
press t3
expect ui bar.crumbs == drum / no effects
press mixer
expect ui bar.mode == master
expect ui bar.crumbs == master / desk
press t3
expect ui bar.crumbs == master / no effects
down shift
press t3
up shift
press enc4
turn enc4 1
press enc4
expect ui bar.crumbs == master / 1/1 gain 2
press synth
down c4
wait 200
expect audio active                         # synth through the master's effect
up c4
expect visible

# A blue click leaves the list for the effect shown; on "no effects" an orange click does nothing (the owner: effects
# are added only from the list)
press synth
down shift
press t3
up shift
expect ui bar.crumbs == synth / effects
press enc1
expect ui bar.crumbs == synth / 1/1 gain
press drum
press t3
expect ui bar.crumbs == drum / no effects
press enc4
expect ui bar.crumbs == drum / no effects

# E104 (the owner): a mode key opens the mode's main page, and the mode left forgets where it was
press synth
down shift
press t3
up shift
turn enc4 1                                 # "add new effect"
press enc4
turn enc4 1                                 # the second
press enc4
expect ui bar.crumbs == synth / 2/2 gain 2
press drum
expect ui bar.crumbs == drum / hit    # the drum's main page
press synth
expect ui bar.crumbs == synth / tone         # the synth's main page, not the effect
press t3
expect ui bar.crumbs == synth / 1/2 gain   # T3 starts again at the first effect
press synth                                 # the mode's own key, pressed again: its main page
expect ui bar.crumbs == synth / tone
