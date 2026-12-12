# The drum sampler's input is the input's own, as the sampler's (modules/sampler/tests/ui/sampler_input.jss): the mic
# key opens where its sample comes from. With a platform's input (the test input, feed) its own sampling page; with
# an input that makes its own sound, that module's page, and a sample handed over there comes back in the drum
# sampler. The input that hands a sample over is the test one (test.hand, tests/modules: an orange click hands the
# first file of "samples"). Run: jimos module test drumsampler.
store put two_hits.wav samples/two hits.wav
module load build:jmod/test/test.hand.jmod     # the inputs: feed, feed 2, hand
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
expect ui list.selected == hand
press enc4
wait 200ms
expect ui bar.mode == input
expect no ui drumsampler.status
expect ui hand.sample == nothing handed over
press enc4                                     # into the drum sampler
wait 300ms
expect ui bar.crumbs == drum / drumsampler
expect ui drumsampler.length == 0.60 s
expect no ui hand.sample
