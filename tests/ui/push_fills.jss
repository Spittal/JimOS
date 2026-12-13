# A module pushed into RAM fills its kind's fixed place if that place is empty (E265; ADR 0018, "The fixed places"):
# on a JimOS with no modules, an input pushed is the input at once (its page, without opening the inputs list), a synth
# pushed plays. A place that has a module is never touched: a second input pushed, and a second synth, change nothing.
# The modules pushed are the core's test modules (tests/modules). No golden.

boot seed none
expect ui empty == no modules installed
press mic                                  # the input's page waits under "no modules installed"
expect ui empty == no modules installed

# an input pushed: the input's place takes it
module load build:jmod/test/test.feed2.jmod
wait 200ms
expect log module: loaded test.feed2 (sim), isolated
expect log module: input: feed 2
expect ui bar.crumbs == input / feed 2
expect ui block.enc3 == 0 dB

# a second input: listed, the place keeps the first
module load build:jmod/test/test.feed.jmod
wait 200ms
expect log module: loaded test.feed (sim), isolated
expect ui bar.crumbs == input / feed 2

# the owner chooses the second; a third pushed doesn't take the choice away
down shift
press mic
up shift
turn enc4 -1                               # the list is by name: feed, then feed 2 (in use)
expect ui list.selected == feed
press enc4
wait 200ms
expect log os: input: feed
expect ui bar.crumbs == input / feed
module load build:jmod/test/test.feed3.jmod
wait 200ms
expect ui bar.crumbs == input / feed

# a synth pushed: the synth's place takes it and it plays; another synth pushed is only listed
press synth
expect ui empty == no synths installed
module load build:jmod/test/test.tone.jmod
wait 200ms
expect ui bar.crumbs == synth / tone
down c4
wait 300ms
expect audio active
up c4
module load build:jmod/test/test.tone2.jmod
wait 200ms
expect log module: loaded test.tone2 (sim), isolated
expect ui bar.crumbs == synth / tone
