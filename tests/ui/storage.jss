# The settings' storage page (the owner, 2026-12-04): where the storage is and what uses it. A bar across the whole
# stock area split by what uses it, then a list of each part in MB (orange scrolls, as every list): the stock
# firmware's, itemised (its top-level files and directories, largest first), JimOS's by kind, free, bad blocks, the
# total, the small-file store. No actions yet. The simulator's numbers are made up (marked "simulated"): the stock area
# as on a unit, JimOS's part from the session's store. Being read for the first 600 ms, as the unit mounts its area.

store put two_hits.wav samples/two hits.wav                 # 52,964 bytes each
store put two_hits.wav samples/another.wav
store put data/sub-warm.jsnd sounds/synth/org.jimos.sub/warm.jsnd
store put two_hits.wav album/recording.wav

down shift
press help
up shift
expect ui list.rows == 4
turn enc4 2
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
expect ui storage.rows == 17
expect ui storage.selected == stock firmware
expect ui storage.stock == 392.6 MB          # 3,141 blocks of 128 KB
expect ui storage.item.content == 330.2 MB   # its items, largest first
expect ui storage.item.mod == 12.0 MB
expect ui storage.item.OP1_vdk.ldr == 2.1 MB
expect ui storage.item.cmel_gamma.dat == <0.1 MB
expect ui storage.item.user == 0 MB
expect ui storage.stock.rest == 48.3 MB      # its blocks beyond its files
expect ui storage.bar.stock == 241           # one part of the bar
expect ui storage.bar.samples == 1           # small, but there
expect visible
expect screen golden/storage.png

turn enc4 10                              # JimOS's
expect ui storage.selected == album
expect ui storage.jimos == 0.3 MB            # its two blocks
expect ui storage.samples == 0.1 MB          # the two WAVs
expect ui storage.sounds == <0.1 MB          # the preset, 92 bytes
expect ui storage.album == <0.1 MB
expect visible
expect screen golden/storage-jimos.png
turn enc4 20                              # clamps at the last row
expect ui storage.selected == small files
expect ui storage.other == 0.1 MB            # JimOS's blocks' room not holding a file
expect ui storage.free == 69.1 MB            # the rest: 553 blocks
expect ui storage.bad == 33.5 MB             # 268
expect ui storage.total == 495.5 MB          # blocks 132-4095
expect ui storage.store == 0.1/6.0 MB        # all but the album (a big file on the unit)
expect visible
expect screen golden/storage-end.png

down help
expect ui help == settings / storage
expect ui hint.0 == orange turn: scroll list
expect ui hint.1 == blue click: back to settings
expect ui hint.2 == a mode key leaves settings
expect ui hint.4 == 4.0 MB of free is kept for the stock os
expect screen golden/storage-help.png
up help

turn enc3 3                               # nothing to change here
expect ui storage.selected == small files
press enc4                                # nothing to open (yet)
expect ui storage == ready
press enc1                                # blue click: back to the list
expect no ui storage
expect ui list.selected == storage
press enc4                                # again: read by now, at the top
expect ui storage == ready
expect ui storage.selected == stock firmware
press synth                               # a mode key leaves settings
expect no ui storage
expect no ui list.rows
expect ui bar.mode == synth
down shift
press help
up shift
expect ui list.rows == 4                  # settings again: the list, not the storage page
