# The expression (ADR 0020, section 3; E283): a channel's expression is the core's state behind the expression
# service; T2 in synth and drum mode is the page of the expression module at the channel's place, shift + T2 the
# expressions installed. A sound's notes follow a change; with no expression module installed the page says so
# and the notes play as the sound has them; an instrument that doesn't declare "expression" plays its own way, and
# the page says that. On the core's test modules (tests/modules): style and drum style, the synth tone, and tone own,
# the same synth under a manifest without the capability. Run: jimos test. No golden: the pages are the kit's blocks.
boot seed tests
press synth
expect ui bar.crumbs == synth / tone
press t2                                         # the synth's expression: a module's page
expect ui bar.crumbs == synth / style
expect ui encoder.enc4 == 8                      # the bend range the core's state has: 2 semitones of 24
midi 90 3c 64                                    # a note held, bent all the way up
midi e0 7f 7f
wait 300ms
expect audio pitch 293.6                         # D: two semitones above middle C
turn enc4 42                                     # a turn asks the service; the page shows the core's state
expect ui encoder.enc4 == 50                     # 12 semitones
midi e0 7f 7f                                    # the wheel's next message is played by it
wait 300ms
expect audio pitch 523.2                         # tone read the expression: the held note is an octave up
down shift
press t2                                         # shift + T2: the expressions installed, the one in use marked
up shift
expect ui bar.crumbs == synth / expressions
expect ui list.rows == 1
expect ui list.selected == style
expect ui list.value == in use
press enc4                                       # chosen: its page, as it was (the settings are the core's, not the page's)
expect ui bar.crumbs == synth / style
expect ui encoder.enc4 == 50
down help                                        # help: the module's settings by name
expect ui help == synth / style
expect ui hint.0 == blue turn: one
up help
press drum                                       # the drum's is its own
press t2
expect ui bar.crumbs == drum / drum style
expect ui encoder.enc1 == 100
down shift
press t2
up shift
expect ui bar.crumbs == drum / expressions
expect ui list.selected == drum style
press enc1                                       # blue: back
press synth
# No expression module installed: the page says so; the notes play with the settings the channel has
store rm modules/test.style.jmod
wait 1500ms
expect log unloaded test.style: its file is gone
press t2
expect ui bar.crumbs == synth / expression
expect ui empty == no expression installed
expect ui empty.hint.0 == notes play with the sound's settings
midi e0 00 40
midi e0 7f 7f
wait 300ms
expect audio pitch 523.2                         # still an octave: the state is the core's, with or without a page
midi 80 3c 00
midi e0 00 40
down shift                                       # the list: none to choose
press t2
up shift
expect ui empty == no expressions installed
press enc1
# The page back (its file copied in): it shows the channel's expression as it is
store put build:jmod/test/test.style.jmod modules/test.style.jmod
wait 1500ms
expect log loaded test.style (disk), isolated
press synth
press t2
expect ui bar.crumbs == synth / style
expect ui encoder.enc4 == 50
# An instrument that doesn't declare "expression" (tone own): T2 says it plays its own way
store put build:jmod/test/test.tone.own.jmod modules/test.tone.own.jmod
wait 1500ms
down shift
press t1                                         # the engines: the new one chosen
up shift
turn enc4 2
expect ui list.selected == tone own
press enc4
press t2
expect ui bar.crumbs == synth / expression
expect ui empty == no expression
expect ui empty.hint.0 == tone own plays its own way
midi 90 3c 64
midi e0 7f 7f
wait 300ms
expect audio pitch 293.6                         # its own bend range, two semitones: the channel's expression isn't its
midi 80 3c 00
midi e0 00 40
down help
expect ui hint.0 == 1: sound | shift: list
expect ui hint.1 == 3: effects | shift: list      # no T2 list for an instrument without an expression
up help
down shift
press t2                                         # shift + T2: nothing to list
up shift
expect ui bar.crumbs == synth / expression
