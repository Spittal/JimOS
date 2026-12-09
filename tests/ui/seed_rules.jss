# The seed rules (ADR 0018, "The default set"): an image writes its default modules into the modules folder on the
# first start of a new set, and the owner's changes stand. A module removed is never written back, even by a later
# version; one replaced by the owner's file is never overwritten; an untouched one is replaced by a newer version, never
# by an older; an id never seeded before is written. The sets (platform/sim/CMakeLists.txt): "old" has drive, delay,
# chef and eq at 1.0.0; "new" has drive, delay and chef at 1.0.1, eq as before, and halo, which "old" never had.
# `seed NAME` runs the rules again as that set's first start would. Run: jimos test.

boot seed old
down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
expect log seed: modules/org.jimos.drive.jmod: written
expect log seed: the image's modules: 4 written, 0 already there, 0 left as you left them
expect log 4 modules loaded from the modules folder (4 linked from the image's copy)
expect store system/seeded
expect store modules/org.jimos.chef.jmod

# The same set at the next start: the record knows it, nothing is looked at
seed old
wait 500ms
expect no log 0 written, 4 already there

# The owner removes the delay and puts a chef of their own (2.0.0) in its place, in disk mode
store rm modules/org.jimos.delay.jmod
store put build:jmod/test/chef-2.0.0.jmod modules/org.jimos.chef.jmod
wait 1500ms
expect log unloaded org.jimos.delay: its file is gone
expect log replaced org.jimos.chef (disk)

# A new version starts: drive is newer and untouched (replaced), delay was removed (not written back), chef is the
# owner's (kept), eq hasn't changed, halo is new (written)
seed new
wait 1500ms
expect log seed: modules/org.jimos.drive.jmod: a newer version written
expect log seed: modules/org.jimos.delay.jmod: removed: not written back
expect log seed: modules/org.jimos.chef.jmod: replaced by yours: kept
expect log seed: modules/org.jimos.halo.jmod: written
expect log seed: the image's modules: 2 written, 1 already there, 2 left as you left them
expect no store modules/org.jimos.delay.jmod
expect log replaced org.jimos.drive (disk)
expect log loaded org.jimos.halo (disk)

# The effects to add: drive, chef, eq, halo; no delay
down shift
press t3
up shift
press enc4
expect ui right.rows == 4
expect ui right.0 == drive
expect ui right.1 == chef
expect ui right.2 == eq
expect ui right.3 == halo
press enc1
press enc1

# An older version starts again: nothing goes back (the drive stays the newer)
seed old
wait 1500ms
expect log seed: modules/org.jimos.drive.jmod: newer than this image's: kept
expect log seed: the image's modules: 0 written, 1 already there, 3 left as you left them

# The owner deletes the record: everything not there is written again (the delay comes back), the owner's chef stays
store rm system/seeded
seed new
wait 1500ms
expect log seed: modules/org.jimos.delay.jmod: written
expect log seed: modules/org.jimos.chef.jmod: a file of yours is there: kept
expect store modules/org.jimos.delay.jmod
expect log loaded org.jimos.delay (disk)
