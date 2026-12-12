# A sound holds its expression (E335; the owner, 2026-12-10: "If I hit shift + T1 to change engine it just swaps
# engine and nothing else. If I hit shift + 1 or shift + 2 etc. that loads a preset which will snap it back to
# whatever the preset's setting is."). Shift + T1 lists the channel's engines, as every place's list: one chosen
# swaps the engine alone, the envelope kept. A sound (shift + 1-8) is loaded whole: its engine, its expression
# module, its settings and curve; one never picked starts as a factory preset, the expression at its start. A sound
# made with another expression module brings that module back.
# Run: jimos test. Golden: golden/presets-expression-engines.png, looked at.

press synth
press t2                                         # the envelope, changed on sound 1
expect ui bar.crumbs == synth / voice
expect ui voice.attack == 4.8 ms
turn enc1 10
expect ui voice.attack == 12 ms

# Shift + T1: the engines, gears in use; bricks chosen swaps the engine alone
down shift
press t1
up shift
expect ui bar.crumbs == synth / engines
expect ui list.selected == gears
expect ui list.value == in use
expect screen golden/presets-expression-engines.png
down help
expect ui hint.3 == 1: sound | shift: this list
up help
turn enc4 1
expect ui list.selected == bricks
press enc4
expect log engine: bricks
expect ui bar.crumbs == synth / bricks
press t2
expect ui bar.crumbs == synth / voice
expect ui voice.attack == 12 ms                  # the envelope kept

# Shift + 2: sound 2, loaded whole (never picked: its factory start, the envelope at its start)
down shift
press s2
up shift
press enc1                                       # out of the browser
press enc1
press t2
expect ui voice.attack == 4.8 ms

# Shift + 1: sound 1 again, whole: bricks, and its envelope
down shift
press s1
up shift
press enc1
press enc1
expect ui bar.crumbs == synth / bricks
press t2
expect ui voice.attack == 12 ms

# Another expression module on sound 1 (swell, installed as a file); sound 2 keeps JimOS's own, and each sound brings
# its module back
store put build:jmod/org.jimos.swell.jmod modules/org.jimos.swell.jmod
wait 1500ms
expect log module: loaded org.jimos.swell (disk), isolated
down shift
press t2
up shift
turn enc4 1
expect ui list.selected == swell
press enc4
expect ui bar.crumbs == synth / swell
press s2
press t2
expect ui bar.crumbs == synth / voice
expect ui voice.attack == 4.8 ms
press s1
press t2
expect ui bar.crumbs == synth / swell
expect ui block.enc1 == 270 ms                   # sound 1's first setting (attack 12 ms, 27 of 100), swell's way
