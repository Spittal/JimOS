# The drum sampler's input is the input's own, as the sampler's (modules/sampler/tests/ui/sampler_input.jss): the mic
# key opens where its sample comes from. With a platform's input (the test input, feed) its own sampling page; with
# the library, that module's page, and a sample chosen there comes back in the drum sampler.
# This session is about the drum sampler working with JimOS's library (org.jimos.library), the one input that hands
# an instrument a sample: it loads it, and fails if the library changes its rows or how a sample is chosen.
# Run: jimos module test drumsampler.
store put two_hits.wav samples/two hits.wav
module load build:jmod/org.jimos.library.jmod  # the inputs: feed, feed 2, the library
wait 700ms                                     # the drive mounted and walked
press drum                                     # the drum's source: the drum sampler, empty
wait 100ms
press mic
expect ui drumsampler.page == sampling
expect ui drumsampler.status == hold a key to sample
down shift
press mic
up shift
turn enc4 2
expect ui list.selected == library
press enc4
wait 200ms
expect ui bar.mode == input
expect no ui drumsampler.status
expect ui list.selected == samples
press enc4                                     # samples
wait 500ms
expect ui list.selected == two hits
press enc4                                     # into the drum sampler
wait 300ms
expect ui bar.crumbs == drum / drumsampler
expect ui drumsampler.length == 0.60 s
expect no ui library.folder
