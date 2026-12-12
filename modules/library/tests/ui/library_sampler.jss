# The library hands a sample to an instrument (ADR 0009; the input service's jim_input_take, ADR 0020): an orange
# click on a file puts it in the synth channel's instrument if that one takes samples, read a piece a pass ("loading"
# in the bar). The instrument is the test one that takes a sample (test.take, tests/modules): the library's side of
# the hand-over, whatever instrument takes it. Run: jimos module test library.
store put data/tone.raw content/audio/factory_synth/tone.raw
module load build:jmod/test/test.take.jmod
instrument synth test.take                  # the synth's source: an instrument that takes a sample, empty
press mic                                   # the library's page
wait 1500ms                                 # the drive mounted and walked
expect ui list.selected == content/audio/factory_synth
press enc4
wait 900ms
expect ui list.selected == tone
expect ui list.value == 177 kB 2.0 s
press enc4                                  # the tone into it: 3 pieces of 64 KB, a pass each
expect log its sample loading               # the old instrument plays on meanwhile, "loading NN%" in the bar
wait 100ms
expect log its sample read: bytes 176400 in pieces 3
expect ui bar.status == tone
press synth
wait 300ms
expect ui take.length == 2.00 s
