# A sampler's input is the input's own (the owner, 2026-12-05): the mic key on a sampler opens where its sample comes
# from. With a platform's input (a route, E212: here the test input, feed), the sampler's sampling page ("hold a key
# to sample"); with an input making its own sound, that module's page over it, heard, where a sample is handed
# straight to it. Shift + mic changes the input from either. The input asks with an action (the input service:
# jim_input_take, the sample's id; ADR 0020), and the instrument comes back with the sample in it.
# The input that hands a sample over is the test one (test.hand, tests/modules: an orange click hands the first file
# of "samples"): the sampler's side of the hand-over, whatever input offers it. Run: jimos module test sampler.
store put two_hits.wav samples/two hits.wav
module load build:jmod/test/test.hand.jmod     # the inputs: feed, feed 2, hand
wait 700ms                                     # the drive mounted and walked

press synth                                    # the synth's source: the sampler, empty
wait 100ms
expect ui empty == no sample

# a platform's input (feed, the input at start): the sampler's own sampling page
press mic
expect ui sampler.page == sampling
expect ui sampler.status == hold a key to sample

# shift + mic, hand: its page in place of "hold a key to sample", heard
down shift
press mic
up shift
expect ui list.selected == feed
turn enc4 2
expect ui list.selected == hand
press enc4
wait 200ms
expect ui bar.mode == input
expect ui hand.sample == nothing handed over
expect no ui sampler.status

# a sample into the sampler: back to it, the sample in it
press enc4                                     # orange click: into the sampler
wait 300ms
expect ui bar.crumbs == synth / sampler
expect ui sampler.page == sound
expect ui sampler.length == 0.60 s
expect no ui hand.sample

# the input is still hand: the mic key opens it again; again: not heard, the page stays (E212: as the sequencer
# key); the synth key goes back to the sampler
press mic
wait 50ms
expect ui bar.mode == input
expect ui hand.sample == two hits
expect no ui sampler.status
press mic
wait 50ms
expect ui bar.mode == input
expect log input off
press synth
wait 50ms
expect ui bar.crumbs == synth / sampler
expect ui sampler.page == sound

# from hand's page, shift + mic, the platform's input: the sampler's sampling page
press mic
wait 50ms
expect ui bar.mode == input
down shift
press mic
up shift
turn enc4 -2
expect ui list.selected == feed
press enc4
wait 50ms
expect ui sampler.page == sampling
expect ui sampler.status == hold a key to sample
expect no ui hand.sample
press mic                                      # back to the sound
expect ui sampler.page == sound
