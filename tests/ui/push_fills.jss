# A module pushed into RAM fills its kind's fixed place if that place is empty (E265; ADR 0018, "The fixed places"):
# on a JimOS with no modules, an input pushed is the input at once (its page, without opening the inputs list), a synth
# pushed plays. A place that has a module is never touched: a second input pushed, and a second synth, change nothing.
# No golden: the pages are radio.jss's and no_modules.jss's.

boot seed none
expect ui empty == no modules installed
press mic                                  # the input's page waits under "no modules installed"
expect ui empty == no modules installed

# an input pushed: the input's place takes it
module load build:jmod/org.jimos.input.line.jmod
wait 200ms
expect log module: loaded org.jimos.input.line (sim), isolated
expect log module: input: line in
expect ui bar.crumbs == input / line in
expect ui block.enc3 == 0 dB

# a second input: listed, the place keeps the first
module load build:jmod/org.jimos.input.mic.jmod
wait 200ms
expect log module: loaded org.jimos.input.mic (sim), isolated
expect ui bar.crumbs == input / line in

# the owner chooses the second; a third pushed doesn't take the choice away
down shift
press mic
up shift
turn enc4 1
expect ui list.selected == mic
press enc4
wait 200ms
expect log os: input: mic
expect ui bar.crumbs == input / mic
module load build:jmod/org.jimos.input.usb.jmod
wait 200ms
expect ui bar.crumbs == input / mic

# a synth pushed: the synth's place takes it and it plays; another synth pushed is only listed
press synth
expect ui empty == no synths installed
module load build:jmod/org.jimos.gears.jmod
wait 200ms
expect ui bar.crumbs == synth / gears
down c4
wait 300ms
expect audio active
up c4
module load build:jmod/org.jimos.bricks.jmod
wait 200ms
expect log module: loaded org.jimos.bricks (sim), isolated
expect ui bar.crumbs == synth / gears
