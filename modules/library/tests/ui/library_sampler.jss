# The library hands a sample to an instrument (ADR 0009; the input service's jim_input_take, ADR 0020): an orange
# click on a file puts it in the synth channel's instrument if that one takes samples, read a piece a pass ("loading"
# in the bar). This session is about the library working with JimOS's sampler (org.jimos.sampler), an instrument that
# takes a sample (no test module does): it loads it, and fails if the sampler changes how it takes or reports one.
# Run: jimos module test library.
store put data/tone.raw content/audio/factory_synth/tone.raw
module load build:jmod/org.jimos.sampler.jmod
instrument synth org.jimos.sampler          # the synth's source: a sampler, empty
press mic                                   # the library's page
wait 1500ms                                 # the drive mounted and walked
expect ui list.selected == content/audio/factory_synth
press enc4
wait 900ms
expect ui list.selected == tone
expect ui list.value == 177 kB 2.0 s
press enc4                                  # the tone into it: 3 pieces of 64 KB, a pass each
expect log its sample loading               # the old sampler plays on meanwhile, "loading NN%" in the bar
wait 100ms
expect log its sample read: bytes 176400 in pieces 3
expect ui bar.status == tone
press synth
wait 300ms
expect ui sampler.length == 2.00 s
