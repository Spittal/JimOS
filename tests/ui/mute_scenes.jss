# E358: mute scenes (the owner, 2026-12-10): in mixer mode, hold shift and hold T1-T4 (scenes 1-4), then press the
# number keys 1-8 to add those tracks to the scene (again: out of it). From then on, while shift + that T key are held,
# only the scene's tracks are heard; released, every track again. A quick shift + T tap is still the key's list.
# The scenes are the core's (audio.c cuts the tracks the multitrack wrote, before the mixer reads them). On the core's
# test modules, the tape the one whose track 1 hums while the transport runs (tests/modules/reel.c, TEST_HUM), so a
# scene is heard: the set is built here, a module at a time. No clock module: no click.
boot seed none
module load build:jmod/test/test.reel.hum.jmod
module load build:jmod/test/test.desk.jmod
module load build:jmod/test/test.tone.jmod
wait 100ms
# Scene 1: track 2 alone (track 1 not in it); scene 2: track 1
press mixer
expect ui bar.crumbs == master / desk
down shift
down t1
press s2
expect ui bar.status == scene 1: 2
up t1
down t2
press s1
press s3
press s3                          # again: out
expect ui bar.status == scene 2: 1
up t2
up shift
expect ui bar.crumbs == master / desk    # held and edited: no list opened
# Played: all, scene 1 (track 1 silent), scene 2 (track 1 heard), all again
press play
wait 300ms
expect audio active
down shift
down t1
wait 300ms                         # held longer than a tap (250 ms): no list when let go
expect audio silent
up t1
expect ui bar.crumbs == master / desk
down t2
wait 300ms
expect audio active
up t2
up shift
wait 200ms
expect audio active
press stop
press stop
wait 200ms
expect audio silent
# A quick tap: the list as before
down shift
press t1
up shift
expect ui bar.crumbs == master / mixers
