# The seed rules (ADR 0018, section 5): an image writes its bundled modules into the modules folder on the
# first start of a new set, and the owner's changes stand. A module removed is never written back, even by a later
# version; one replaced by the owner's file is never overwritten; an untouched one is replaced by a newer version, never
# by an older; an id never seeded before is written. The sets (tests/modules/CMakeLists.txt, the core's test effects):
# "tests-old" has gain, gain 2, gain 3 and gain 4 at 1.0.0; "tests-new" has gain, gain 2 and gain 3 at 1.0.1, gain 4 as
# before, and gain 5, which "tests-old" never had.
# `seed NAME` runs the rules again as that set's first start would. Run: jimos test.

boot seed tests-old
down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
expect log seed: modules/test.gain.jmod: written
expect log seed: the image's modules: 4 written, 0 already there, 0 left as you left them
expect log 4 modules loaded from the modules folder (4 linked from the image's copy)
expect store system/seeded
expect store modules/test.gain3.jmod

# The same set at the next start: the record knows it, nothing is looked at
seed tests-old
wait 500ms
expect no log 0 written, 4 already there

# The owner removes gain 2 and puts a gain 3 of their own (2.0.0) in its place, in disk mode
store rm modules/test.gain2.jmod
store put build:jmod/test/test.gain3-2.0.0.jmod modules/test.gain3.jmod
wait 1500ms
expect log unloaded test.gain2: its file is gone
expect log replaced test.gain3 (disk)

# A new version starts: gain is newer and untouched (replaced), gain 2 was removed (not written back), gain 3 is the
# owner's (kept), gain 4 hasn't changed, gain 5 is new (written)
seed tests-new
wait 1500ms
expect log seed: modules/test.gain.jmod: a newer version written
expect log seed: modules/test.gain2.jmod: removed: not written back
expect log seed: modules/test.gain3.jmod: replaced by yours: kept
expect log seed: modules/test.gain5.jmod: written
expect log seed: the image's modules: 2 written, 1 already there, 2 left as you left them
expect no store modules/test.gain2.jmod
expect log replaced test.gain (disk)
expect log loaded test.gain5 (disk)

# The effects to add: gain, gain 3, gain 4, gain 5; no gain 2
down shift
press t3
up shift
press enc4
expect ui right.rows == 4
expect ui right.0 == gain
expect ui right.1 == gain 3
expect ui right.2 == gain 4
expect ui right.3 == gain 5
press enc1
press enc1

# An older version starts again: nothing goes back (gain stays the newer)
seed tests-old
wait 1500ms
expect log seed: modules/test.gain.jmod: newer than this image's: kept
expect log seed: the image's modules: 0 written, 1 already there, 3 left as you left them

# The owner deletes the record: everything not there is written again (gain 2 comes back), the owner's gain 3 stays
store rm system/seeded
seed tests-new
wait 1500ms
expect log seed: modules/test.gain2.jmod: written
expect log seed: modules/test.gain3.jmod: a file of yours is there: kept
expect store modules/test.gain2.jmod
expect log loaded test.gain2 (disk)
