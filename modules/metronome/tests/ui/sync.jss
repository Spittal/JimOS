# Sync (issue #73; the guide, 10.4-10.6): shift + green picks free, send or follow. Sending, "send" by the tempo;
# following with no clock coming, "ext?" (the tempo its own until one comes). What is sent and followed is the
# module's C test (tests/test_metronome.c), with the core around it.

press tempo
expect ui metronome.sync_mode == free
down shift
turn enc2 1
wait 50ms
expect ui metronome.sync_mode == send
expect screen golden/sync-shift.png
up shift
wait 50ms
expect ui metronome.sync == send
down shift
turn enc2 1
up shift
wait 50ms
expect ui metronome.sync == ext?
expect screen golden/sync-follow.png
turn enc1 5                       # no clock: the tempo is still the page's
wait 100ms
expect ui metronome.tempo == 125.0
