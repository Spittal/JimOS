boot seed bundled   # TODO: among the bundled set still
# The library (an input, chosen on shift + mic's list; ADR 0009): a folder's samples in a list, the highlighted one
# loaded and played, its waveform below the list with the playhead (the owner, 2026-12-03: previews where samples are
# used).

store put two_hits.wav samples/two hits.wav
store put two_hits.wav samples/another.wav
press mic
down shift
press mic                                   # the inputs: mic, line in, usb in, fm radio, library
up shift
turn enc4 4
press enc4                                  # the library: its page, the input on
wait 1100ms                                  # the drive read (the simulator's: ready at 600 ms), then walked
expect ui list.selected == samples
press enc4                                  # into JimOS's own folder
turn enc4 1                                 # and back: the highlighted one plays again from its start
wait 100ms
turn enc4 -1
wait 300ms
expect ui library.folder == samples
expect screen golden/library-preview.png
