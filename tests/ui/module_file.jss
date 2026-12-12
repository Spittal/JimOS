# Module files (ADR 0018): a module added while the OS runs replaces the one of its id in place, at the next block,
# its places keeping their values and state; unloaded, the modules folder's version comes back. Here the module is
# the core's test effect (tests/modules: gain), another version of its file pushed into RAM over the one the folder
# holds. Run: jimos test. No golden: its page is the kit's blocks.
boot seed tests
down synth                                  # the OS starts on the multitrack (the owner, 2026-12-09): this session's synth page
up synth
down shift
press t3
up shift
press enc4                                  # into the effects to add
expect ui right.selected == gain
press enc4                                  # add it: its page
expect ui bar.crumbs == synth / 1/1 gain
turn enc1 -20                               # its value changed, so the values kept show
expect ui encoder.enc1 == 30
# The pushed file replaces the folder's where it is: the same page, the same values
module load build:jmod/test/test.gain-1.1.0.jmod
wait 100ms
expect log replaced test.gain
expect ui bar.crumbs == synth / 1/1 gain
expect ui encoder.enc1 == 30
# It plays: a chord through it
down c4
down e4
down g4
wait 1s
expect audio active
up c4
up e4
up g4
# Loaded again (a new build pushed): replaced again, nothing lost
module load build:jmod/test/test.gain-1.1.0.jmod
wait 100ms
expect ui encoder.enc1 == 30
# Unloaded: the folder's back in its place
module unload test.gain
wait 100ms
expect log unloaded test.gain: its file's version back
expect ui bar.crumbs == synth / 1/1 gain
expect ui encoder.enc1 == 30
# A library that isn't there: said, and nothing changes
module load nothing
expect log module load: can't read the library
expect ui bar.crumbs == synth / 1/1 gain
