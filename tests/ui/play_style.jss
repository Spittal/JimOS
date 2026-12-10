# The play style (ADR 0020, section 3; E283): a channel's play style is the core's state behind the play-style
# service; T2 in synth and drum mode is the page of the play-style module at the channel's place, shift + T2 the play
# styles installed. A sound's notes follow a change at once; with no play-style module installed the page says so
# and the notes play as the sound has them; an instrument that doesn't declare "play-style" plays its own way, and
# the page says that. Run: jimos test. Goldens: golden/play-style-*.png, looked at before committing.

press synth
expect ui bar.crumbs == synth / gears
press t2                                         # the synth's play style: the voice page, a module (modules/playstyle)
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
expect audio silent                              # gears read the play style: the note is gone while the key is held
up c4
down shift                                       # the shift layer: play mode, glide, unison, bend range
expect ui voice.layer == play mode
turn enc1 1                                      # blue: mono (the golden shows it)
expect ui voice.glide == off
turn enc2 50
expect ui voice.glide != off
expect screen golden/play-style-mode.png

press t2                                         # shift + T2: the play styles installed, the one in use marked
up shift
expect ui bar.crumbs == synth / play styles
expect ui list.rows == 1
expect ui list.selected == voice
expect ui list.value == in use
expect screen golden/play-style-list.png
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

press drum                                       # the drum's is its own: the dynamic envelope (modules/drumstyle)
press t2
expect ui bar.crumbs == drum / envelope
expect ui drumenv.attack == 100%
down shift
press t2
up shift
expect ui bar.crumbs == drum / play styles
expect ui list.selected == envelope
press enc1                                       # blue: back
press synth

# No play-style module installed: the page says so; the notes play with the settings the channel has
store rm modules/org.jimos.playstyle.jmod
wait 1500ms
expect log unloaded org.jimos.playstyle: its file is gone
press t2
expect ui bar.crumbs == synth / play style
expect ui empty == no play style installed
expect ui empty.hint.0 == notes play with the sound's settings
expect screen golden/play-style-none.png
down c4
wait 100ms
expect audio active
wait 2s
expect audio silent                              # still no sustain: the state is the core's, with or without a page
up c4
down shift                                       # the list: none to choose
press t2
up shift
expect ui empty == no play styles installed
press enc1

# The page back (its file copied in): it shows the channel's play style as it is
store put build:jmod/org.jimos.playstyle.jmod modules/org.jimos.playstyle.jmod
wait 1500ms
expect log loaded org.jimos.playstyle (disk), isolated
press synth
press t2
expect ui bar.crumbs == synth / voice
expect ui voice.attack == 12 ms
expect ui voice.sustain == 0%

# An instrument that doesn't declare "play-style" (the sine under such a manifest): T2 says it plays its own way
store put build:jmod/test/sine-9.0.0.jmod modules/org.jimos.sine.jmod
wait 1500ms
instrument synth sine
press t2
expect ui bar.crumbs == synth / play style
expect ui empty == no play style
expect ui empty.hint.0 == sine plays its own way
expect screen golden/play-style-own.png
down c4
wait 2s
expect audio active                              # its own envelope holds the note: the channel's play style isn't its
up c4
down help
expect ui hint.0 == 1: sound
expect ui hint.1 == 3: effects | shift: list      # no T2 list for an instrument without a play style
up help
down shift
press t2                                         # shift + T2: nothing to list
up shift
expect ui bar.crumbs == synth / play style
