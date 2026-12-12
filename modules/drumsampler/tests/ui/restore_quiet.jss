boot seed bundled   # TODO: among the bundled set still
# E147: a setup restored is not saved again unless something changes. The drum sampler's 2 MB sample loads over 33
# passes (about 1 s here, longer on the unit), past the moment the setup's baseline was taken; it used to read as a
# change, and the setup was saved again at every start with nothing touched.
store put data/long.raw samples/long.raw
store put data/drumsampler.setup live/setup
wait 12s
expect log setup restored
expect log its sample read: bytes 2120960
expect no log setup saved
