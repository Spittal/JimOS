# The voice page and the drum's envelope page as the channels' expression (E283; once the start of expression.jss,
# whose core part runs on the core's test modules now): a turn asks the expression service and the page shows the
# core's state; the test synth's notes follow at once; shift holds the play mode layer.
# Run: jimos module test playstyle. Golden: golden/expression-mode.png.
# A module's session has no other module of its kind (docs/modules.md, "Sessions"): the list of expressions wants a second, so the
# test expression page (style) is loaded beside the voice page, which keeps its place.
module load build:jmod/test/test.style.jmod
wait 5s                                     # the bar's "loaded" notice gone
press synth
expect ui bar.crumbs == synth / tone
press t2                                         # the synth's expression: the voice page, a module (modules/playstyle)
expect ui bar.crumbs == synth / voice
expect ui voice.layer == envelope
expect ui voice.attack == 4.8 ms
expect ui voice.sustain == 70%
turn enc1 10                                     # a turn asks the service; the page shows the core's state
expect ui voice.attack == 12 ms
turn enc3 -70                                    # no sustain: a held note dies away
expect ui voice.sustain == 0%
turn enc2 -60                                    # a short decay
down c4
wait 100ms
expect audio active
wait 2s
expect audio silent                              # the synth read the expression: the note is gone while the key is held
up c4
down shift                                       # the shift layer: play mode, glide, unison, bend range
expect ui voice.layer == play mode
turn enc1 1                                      # blue: mono (the golden shows it)
expect ui voice.glide == off
turn enc2 50
expect ui voice.glide != off
expect screen golden/expression-mode.png

press t2                                         # shift + T2: the expressions installed, the one in use marked
up shift
expect ui bar.crumbs == synth / expressions
expect ui list.rows == 2                         # by name: the test expression page (style), then voice
expect ui list.selected == voice
expect ui list.value == in use
press enc4                                       # chosen: its page, as it was (the settings are the core's, not the page's)
expect ui bar.crumbs == synth / voice
expect ui voice.layer == envelope
expect ui voice.attack == 12 ms
expect ui voice.sustain == 0%

down help                                        # help: the module's settings by name, and T2's shift
expect ui help == synth / voice
expect ui hint.0 == blue turn: attack | shift: play mode
expect ui hint.3 == orange turn: release | shift: bend range
up help

press drum                                       # the drum's is its own: here the test one (drum style)
press t2
expect ui bar.crumbs == drum / drum style
down shift
press t2
up shift
expect ui bar.crumbs == drum / expressions
expect ui list.selected == drum style
press enc1                                       # blue: back
press synth
