boot seed bundled   # TODO: among the bundled set still
# A sampler's input is the input's own (the owner, 2026-12-05): the mic key on a sampler opens where its sample comes
# from. With a platform's input (the mic, the line in: a route, E212), the sampler's sampling page ("hold a key to
# sample"); with an input making its own sound (the library), that module's page over it, heard, where any sample on
# the drive is loaded straight into it. Shift + mic
# changes the input from either. The library asks with an action (the input service: jim_input_take, the sample's id; ADR 0020),
# and the instrument comes back with the sample in it. The same for the drum sampler.

store put two_hits.wav samples/two hits.wav
store put data/tone.raw content/audio/factory_synth/tone.raw
wait 700ms                                     # the drive mounted and walked

press synth
instrument synth sampler                       # the synth's source: a sampler, empty
wait 100ms
expect ui empty == no sample

# the mic (the input at start): the sampler's own sampling page
press mic
expect ui sampler.page == sampling
expect ui sampler.status == hold a key to sample

# shift + mic, the library: its page in place of "hold a key to sample", heard
down shift
press mic
up shift
expect ui list.selected == mic
turn enc4 4
expect ui list.selected == library
press enc4
wait 200ms
expect ui bar.mode == input
expect ui list.rows == 2                       # the folders
expect ui row.0 == samples
expect no ui sampler.status
expect screen golden/sampler-input-library.png

# a sample into the sampler: back to it, the sample in it
turn enc4 1
press enc4                                     # into content/audio/factory_synth
wait 900ms
expect ui list.selected == tone
press enc4                                     # orange click: into the sampler
expect log its sample loading
wait 300ms
expect ui bar.crumbs == synth / sampler
expect ui sampler.page == sound
expect ui sampler.length == 2.00 s
expect no ui library.folder

# the input is still the library: the mic key opens it again, where it was; again: not heard, the page stays (E212: as
# the sequencer key); the synth key goes back to the sampler
press mic
wait 50ms
expect ui bar.mode == input
expect ui library.folder == content/audio/factory_synth
expect no ui sampler.status
press mic
wait 50ms
expect ui bar.mode == input
expect log input off
press synth
wait 50ms
expect ui bar.crumbs == synth / sampler
expect ui sampler.page == sound

# from the library's page, shift + mic, the mic: the sampler's sampling page
press mic
wait 50ms
expect ui bar.mode == input
down shift
press mic
up shift
turn enc4 -4
expect ui list.selected == mic
press enc4
wait 50ms
expect ui sampler.page == sampling
expect ui sampler.status == hold a key to sample
expect no ui library.folder
press mic                                      # back to the sound
expect ui sampler.page == sound

# the drum sampler, the same: the mic, then the library, a sample into it
press drum
instrument drum drumsampler
wait 100ms
press mic
expect ui drumsampler.page == sampling
expect ui drumsampler.status == hold a key to sample
down shift
press mic
up shift
turn enc4 4
press enc4
wait 200ms
expect ui bar.mode == input
expect no ui drumsampler.status
expect ui list.selected == samples              # the library put again: at its top
press enc4                                     # samples
wait 500ms
expect ui list.selected == two hits
press enc4                                     # into the drum sampler
wait 300ms
expect ui bar.crumbs == drum / drumsampler
expect ui drumsampler.length == 0.60 s
expect no ui library.folder
