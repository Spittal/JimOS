# A second synth expression with its own envelope (E296; modules/swell, the example of docs/modules.md's "The
# envelope's curve"): installed as a file it loads isolated, shift + T2 chooses it, its page is the kit's blocks from
# its four parameters, and the instrument on the channel (gears, which knows nothing of it) plays its curve: nothing
# through the delay, then the rise. The four values are the expression's first four settings, each module reading
# them its own way: back on JimOS's page they are attack, decay, sustain and release again.
# Run: jimos test. Golden: golden/expression-swell.png, looked at.

press synth
store put build:jmod/org.jimos.swell.jmod modules/org.jimos.swell.jmod
wait 1500ms
expect log module: loaded org.jimos.swell (disk), isolated

down shift
press t2                                         # shift + T2: the expressions installed
up shift
expect ui list.rows == 2
expect ui list.selected == voice
expect ui list.value == in use
turn enc4 1
expect ui list.selected == swell
press enc4                                       # an orange click: used, its page
expect ui bar.crumbs == synth / swell
expect ui block.enc1.label == delay
expect ui block.enc2.label == rise
expect ui block.enc3.label == pulse
expect ui block.enc4.label == release
expect ui block.enc1 == 170 ms                   # the channel's first setting as it was (JimOS's attack, 17 of 100)

turn enc1 100                                    # the longest delay, the shortest rise and release
turn enc2 -100
turn enc4 -100
expect ui block.enc1 == 1.0 s
expect ui block.enc2 == 5 ms
expect ui block.enc4 == 5 ms
expect screen golden/expression-swell.png

down c4
wait 600ms
expect audio silent                              # the delay: the key is down and nothing sounds yet
wait 700ms
expect audio active                              # then the rise, and the pulse while it is held
up c4
wait 400ms
expect audio silent                              # the release

down help
expect ui hint.0 == blue turn: delay
expect ui hint.3 == orange turn: release
up help

# Back to JimOS's page: the same four settings are its attack, decay, sustain and release, and its curve plays
down shift
press t2
up shift
expect ui list.selected == swell
expect ui list.value == in use
turn enc4 -1
press enc4
expect ui bar.crumbs == synth / voice
expect ui voice.attack == 10 s
expect ui voice.release == 5.0 ms
turn enc1 -100
expect ui voice.attack == 1.0 ms
down c4
wait 100ms
expect audio active                              # no delay any more: the classic curve
up c4
