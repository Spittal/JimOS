# Drum kits in the sound browser (docs/further-reading/plans/m5-presets.md): in drum mode shift + 1 lists the drum channel's engines,
# and a drumsynth preset is a kit: its 24 keys' controls, loaded through the module's load() (ABI 6). The factory kits
# share one layout (kick, kick 2, snare...), so a sequence still makes sense after a kit change. Run: jimos module test drumsynth.
# Goldens: golden/presets-drum-*.png, looked at before committing.

# A module's session has no other module of its kind (docs/modules.md, "Sessions"): the engines' column wants more, so the test
# drums (hit, hit 2) are loaded beside the drum synth, which keeps the channel.
module load build:jmod/test/test.hit.jmod
module load build:jmod/test/test.hit2.jmod
wait 5s                                     # the bar's "loaded" notice gone
press drum
press f3                                    # the kick, as the default kit has it
expect ui drumsynth.key == kick
expect ui drumsynth.pitch == 50 hz
expect ui drumsynth.decay == 450 ms

down shift
press s1
up shift
expect ui bar.crumbs == drum / sound 1 / drumsynth
expect ui left.rows == 3                    # by name: drumsynth, then the test drums (hit, hit 2)
expect ui left.selected == drumsynth
expect ui right.rows == 6                   # init, four kits, save new preset
expect ui right.1 == standard
expect ui right.4 == lo-fi
press enc4
expect ui right.selected == init
turn enc4 3                                 # init -> standard -> tight -> boomy
expect log loaded drumsynth / boomy
expect ui right.current == boomy
expect screen golden/presets-drum-kits.png
press enc4                                  # keep it
expect ui bar.crumbs == drum / drumsynth: boomy
press f3                                    # the same key, the boomy kick: lower, longer
expect audio active
expect ui drumsynth.key == kick
expect ui drumsynth.pitch == 42 hz
expect ui drumsynth.decay == 674 ms
expect screen golden/presets-drum-boomy.png

# Another kit, same layout: key 2 is still the snare
down shift
press s1
up shift
turn enc4 -1                                # boomy -> tight
expect log loaded drumsynth / tight
press enc4
press g3                                    # key 2
expect ui drumsynth.key == snare
expect ui drumsynth.decay == 135 ms             # tight: shorter than the standard 220 ms
