# The settings' storage page (the owner, 2026-12-04; ADR 0011): what the storage holds. A bar across the whole drive
# split by what uses it, then a list of each part in MB (orange scrolls, as every list): used and its kinds, free, bad
# blocks, the total. No actions yet. The simulator's numbers are made up (marked "simulated"): a unit's drive, the
# session's files plus 350 MB as a unit's content. Being read for the first 600 ms, as the unit mounts.

boot seed tests                             # the core's test modules (tests/modules)
store put two_hits.wav samples/two hits.wav                 # 52,964 bytes each
store put two_hits.wav samples/another.wav
store put data/warm.jsnd sounds/synth/test.tone/warm.jsnd
store put two_hits.wav album/recording.wav

down shift
press help
up shift
expect ui list.rows == 6
turn enc4 3
expect ui list.selected == storage
expect ui list.value == >                 # it opens something: the orange arrow
down help
expect ui hint.0 == orange turn: scroll list
expect ui hint.1 == orange click: open it
up help
press enc4                                # orange click: the page
expect ui storage == reading
expect ui empty == reading storage
expect ui bar.crumbs == settings / storage
expect ui bar.back
expect ui bar.status == simulated
expect screen golden/storage-reading.png

wait 1s                                   # read: the numbers
expect ui storage == ready
expect ui storage.rows == 9
expect ui storage.selected == used
expect ui storage.used == 350.2 MB           # the files, and the simulator's 350 MB as a unit's content
expect ui storage.bar.samples == 1           # small, but there
expect visible
expect screen golden/storage.png

turn enc4 3                               # the kinds
expect ui storage.selected == album
expect ui storage.samples == 0.1 MB          # the two WAVs
expect ui storage.sounds == <0.1 MB          # the preset, 92 bytes
expect ui storage.album == <0.1 MB
expect visible
expect screen golden/storage-jimos.png
turn enc4 20                              # clamps at the last row
expect ui storage.selected == total
expect ui storage.other == 350.0 MB          # every other file
expect ui storage.free == 111.8 MB
expect ui storage.bad == 33.5 MB             # 268 blocks
expect ui storage.total == 495.5 MB          # blocks 132-4095
expect visible
expect screen golden/storage-end.png

down help
expect ui help == settings / storage
expect ui hint.0 == orange turn: scroll list
expect ui hint.1 == blue click: back to settings
expect ui hint.2 == a mode key leaves settings
expect ui hint.3 == 3: disk mode
expect ui hint.4 == 4.0 MB of free is kept for te-boot
up help

turn enc3 3                               # nothing to change here
expect ui storage.selected == total
press enc4                                # nothing to open (yet)
expect ui storage == ready
press enc1                                # blue click: back to the list
expect no ui storage
expect ui list.selected == storage
press enc4                                # again: read by now, at the top
expect ui storage == ready
expect ui storage.selected == used
press synth                               # a mode key leaves settings
expect no ui storage
expect no ui list.rows
expect ui bar.mode == synth
down shift
press help
up shift
expect ui list.rows == 6                  # settings again: the list, not the storage page
