# Disk mode (docs/further-reading/plans/disk-mode.md; the OP-1 guide v2.2, §13.5, p. 40: DISK is T3 in COM mode): T3 on the settings'
# storage page puts the storage's files on a computer as a disk. Its page takes every key: notes play nothing. The
# simulator has no USB: the computer never comes, so the page waits for one, and a mode key leaves at once (with a
# computer that hasn't ejected, a mode key asks first; on the unit, E159).

boot seed tests                             # the core's test modules (tests/modules)
store put two_hits.wav samples/two hits.wav

down shift
press help
up shift
turn enc4 3
press enc4                                # the storage page
wait 1s
press t3                                  # disk mode
expect ui bar.crumbs == settings / disk mode
expect ui empty == disk mode
expect ui empty.hint.0 == connect usb to a computer
expect ui empty.hint.1 == the files show up as the disk jimos
expect ui empty.hint.2 == room for 100.0 MB
expect screen golden/disk-mode.png

press c4                                  # a note: nothing plays, the page stays
expect ui empty == disk mode
down help
expect ui help == disk mode
expect ui hint.0 == the files are on the computer as a disk
expect ui hint.2 == a mode key leaves (eject first)
up help

press synth                               # no computer: a mode key leaves at once
wait 300ms
expect ui storage == ready
expect ui bar.crumbs == settings / storage
expect no log disk mode can't start
