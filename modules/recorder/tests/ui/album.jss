boot seed bundled   # TODO: among the bundled set still
# Album (M5, docs/plans/m5-mix.md; ADR 0009): COM shows the recorder; T1 records the master, T3 stops; the host writes
# the recording to storage as a WAV once it ends (album/recording.wav).

press usb
expect ui bar.mode == album
expect no store album/recording.wav
press t1                       # record
down c4
wait 500ms
up c4
wait 200ms
expect no store album/recording.wav    # not while recording
press t3                       # stop
wait 100ms
expect store album/recording.wav
expect screen golden/album-recorded.png
