boot seed bundled   # TODO: among the bundled set still
# The drumsynth in drum mode (E98): a key plays its sound, the encoders edit the key played last, shift reaches its
# other four controls, the keyboard keeps playing the drumsynth from tape mode. Run: jimos test.
# Goldens: golden/drumsynth-*.png, looked at before committing.

press drum
expect ui bar.mode == drum
expect ui bar.crumbs == drum / drumsynth    # the drum slot's module
expect ui drumsynth.key == kick              # key 0 until another is played

press f3                                # the keyboard's first key: the kick
expect audio active
expect ui drumsynth.key == kick
expect ui drumsynth.pitch == 50 hz
expect ui drumsynth.decay == 450 ms
expect ui drumsynth.sweep == 2.5 oct
expect screen golden/drumsynth-kick.png
expect visible

press c4                                # the open hat (key 7)
expect ui drumsynth.key == open hat
expect ui drumsynth.noise == 98%
expect ui drumsynth.choke == group 1
turn enc2 -10                           # green: its decay, shorter
expect ui drumsynth.decay == 199 ms
press b3                                # the closed hat (key 6): its own decay, untouched
expect ui drumsynth.key == hat
expect ui drumsynth.decay == 60 ms

down shift
turn enc4 12                            # shift + orange: the hat's drive
up shift
expect ui drumsynth.drive == 25%
expect screen golden/drumsynth-hat-edited.png

down help
expect ui help == drum / drumsynth         # its controls, left to right (ui-kit.md help conventions)
expect ui hint.0 == blue turn: pitch | shift: colour
expect ui hint.1 == green turn: decay | shift: shape
expect ui hint.2 == white turn: sweep | shift: choke
expect ui hint.3 == orange turn: noise | shift: drive
up help

press tape                              # the keyboard keeps playing the drumsynth (the instrument chosen last)
press f3
expect audio active
expect log mode multitrack
