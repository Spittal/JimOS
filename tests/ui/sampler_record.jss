# Sampling into the sampler (M5, ADR 0009: an instrument declaring "input" hears the platform's input, monitored or not):
# the mic key's sampling page, a key held while the input plays two tones, then the recording played.

down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
instrument synth sampler
press mic                                        # the sampler's own: its sampling page
expect ui bar.crumbs == synth / sampler
input wav two_hits.wav                           # 0.6 s from now: two decaying tones
down c4                                          # held: sampling
wait 1s
up c4
wait 300ms
expect ui sampler.page == sound
expect ui sampler.length == 1.00 s
expect screen golden/sampler-recorded.png
down c4
wait 100ms
expect audio active                              # the recording played
up c4
