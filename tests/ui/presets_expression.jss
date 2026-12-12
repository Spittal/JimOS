# A sound holds its expression (E335; the owner, 2026-12-10: "If I hit shift + T1 to change engine it just swaps
# engine and nothing else. If I hit shift + 1 or shift + 2 etc. that loads a preset which will snap it back to
# whatever the preset's setting is."). Shift + T1 lists the channel's engines, as every place's list: one chosen
# swaps the engine alone, the expression kept. A sound (shift + 1-8) is loaded whole: its engine, its expression
# module, its settings and curve; one never picked starts as a factory preset, the expression at its start.
# Run: jimos test. Golden: golden/presets-expression-engines.png, looked at.

boot seed tests                             # the core's test modules (tests/modules)
press synth
press t2                                         # the expression module's page: a setting changed on sound 1
expect ui bar.crumbs == synth / style
expect ui encoder.enc1 == 17
turn enc1 10
expect ui encoder.enc1 == 27

# Shift + T1: the engines, tone in use; tone 2 chosen swaps the engine alone
down shift
press t1
up shift
expect ui bar.crumbs == synth / engines
expect ui list.selected == tone
expect ui list.value == in use
expect screen golden/presets-expression-engines.png
down help
expect ui hint.3 == 1: sound | shift: this list
up help
turn enc4 1
expect ui list.selected == tone 2
press enc4
expect log engine: tone 2
expect ui bar.crumbs == synth / tone 2
press t2
expect ui bar.crumbs == synth / style
expect ui encoder.enc1 == 27                     # the expression kept

# Shift + 2: sound 2, loaded whole (never picked: its factory start, the expression at its start)
down shift
press s2
up shift
press enc1                                       # out of the browser
press enc1
press t2
expect ui encoder.enc1 == 17

# Shift + 1: sound 1 again, whole: tone 2, and its expression
down shift
press s1
up shift
press enc1
press enc1
expect ui bar.crumbs == synth / tone 2
press t2
expect ui encoder.enc1 == 27
