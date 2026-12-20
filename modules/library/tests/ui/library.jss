# The sample library over the whole drive (E139; ADR 0011: the drive is storage, and what is on it is in the
# library where it is, nothing imported): the folders holding audio at the top, JimOS's samples/ first; an orange
# click enters one, a blue click goes back; each file with its size and length. .raw (headerless 16-bit mono) and .wav
# (stereo mixed down; .aif too, tested in tests/test_store.c); placeholders under 64 bytes left out. The fixtures are synthetic tones
# (tools/gen_test_samples.py). A sample into an instrument: library_sampler.jss. Run: jimos module test library. Goldens: golden/library-*.png, looked at before committing.
# The library runs isolated (E289): the samples service answers it after the call, so its rows come a few passes after
# they are asked for and a sample two 8 KB pieces a pass; the waits here give it those passes.

store put two_hits.wav samples/two hits.wav
store put data/tone.raw content/audio/factory_synth/tone.raw
store put data/blip.raw content/audio/drum/blip.raw
store put data/chord.wav content/audio/drum/chord.wav
store put data/placeholder.raw content/audio/drum/empty.raw
store put data/blip.raw user/audio/drum/blip 2.raw
store put data/warm.jsnd content/notes/warm.jsnd                   # not audio: no folder for it
press mic                                   # the library is the input here (the only input here): its page, heard
expect ui empty == reading the drive        # mounting (the simulator's 600 ms), then walked a step a pass
wait 1800ms
expect ui list.rows == 4
expect ui row.0 == samples
expect ui row.1 == content/audio/drum
expect ui row.2 == content/audio/factory_synth
expect ui row.3 == user/audio/drum
expect ui list.value == >
expect no ui list.press                     # a folder opens: its arrow, no click
expect screen golden/library-folders.png

turn enc4 1
press enc4                                  # into content/audio/drum: the placeholder left out
wait 300ms
expect ui library.folder == content/audio/drum
expect ui list.rows == 2
expect ui list.selected == blip
expect ui list.value == 23 kB 0.3 s
turn enc4 1                                 # a stereo WAV, mixed down
wait 400ms
expect ui list.selected == chord
expect ui list.value == 89 kB 0.5 s
expect ui library.waveform == chord
expect ui list.press == chord               # a sample: an orange click takes it, so its click is shown
expect screen golden/library-folder.png

press enc1                                  # back to the folders, on the one it came from
wait 200ms
expect ui list.selected == content/audio/drum
turn enc4 1
press enc4                                  # content/audio/factory_synth
wait 900ms
expect ui list.selected == tone
expect ui list.value == 177 kB 2.0 s
