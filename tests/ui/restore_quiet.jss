# E147: a setup restored is not saved again unless something changes. The test instrument's 2 MB sample loads over 33
# passes (about 1 s here, longer on the unit), past the moment the setup's baseline was taken; it used to read as a
# change, and the setup was saved again at every start with nothing touched.
# data/take.setup: the setup as the power switch saves it among the test modules, the instrument that takes a sample
# (test.take) the synth channel's source with samples/long.raw (`boot seed tests`, `module load
# build:jmod/test/test.take.jmod`, `instrument synth test.take samples/long.raw`, `switch off` in a simulator with
# --store, then its live/setup). Run: jimos test restore_quiet.
boot seed tests                             # the core's test modules (tests/modules)
module load build:jmod/test/test.take.jmod  # in no set: there before the setup is read
store put data/long.raw samples/long.raw
store put data/take.setup live/setup
wait 12s
expect log setup restored
expect log its sample read: bytes 2120960 in pieces 33
expect no log setup saved
press synth
expect ui bar.crumbs == synth / take
expect ui take.length == 24.05 s
