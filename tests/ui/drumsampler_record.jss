# Sampling into the drum sampler in drum mode (M5; the owner, 2026-12-03: does it work?): the mic key's sampling page,
# a key held while the input plays two hits, then the recording cut into 24 parts, one per key, each playing its own.

instrument drum drumsampler
press drum
press mic                                        # the drum sampler's own: its sampling page
expect ui bar.crumbs == drum / drumsampler
input wav two_hits.wav                           # 0.6 s from now
down c4                                          # held: sampling
wait 1s
up c4
wait 300ms
expect ui drumsampler.length == 1.00 s
expect ui drumsampler.page == kit
expect screen golden/drumsampler-recorded.png
down f3                                          # the first key: the recording's first part
wait 100ms
expect audio active
up f3
wait 500ms
down e5                                          # the last key: its last part, the second hit's tail
wait 100ms
expect ui drumsampler.key == 24
up e5
