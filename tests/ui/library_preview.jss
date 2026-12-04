# The library (shift + mic, an input source; ADR 0009): its samples in a list, the highlighted one loaded and played,
# its waveform below the list with the playhead (the owner, 2026-12-03: previews where samples are used).

store put two_hits.wav samples/two hits.wav
store put two_hits.wav samples/another.wav
press mic
down shift
press mic
press mic
up shift
wait 1100ms                                 # the input's pop-up (shift + mic) gone
turn enc4 1                                 # and back: the highlighted one plays again from its start
wait 100ms
turn enc4 -1
wait 300ms
expect screen golden/library-preview.png
