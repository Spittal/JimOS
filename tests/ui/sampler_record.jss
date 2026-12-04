# Sampling into the sampler (M5, ADR 0009: a JIM_FLAG_INPUT source hears the platform's input, monitored or not):
# the mic key's sampling page, a key held while the input plays two tones, then the recording played.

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

# Rec held and a key (the owner, as the OP-1 field does): sampling at once from the sound page, the input's level shown
# while the key is held, the sound page back after.
input wav two_hits.wav
down rec
down e4
expect ui sampler.page == sampling
expect ui sampler.status == recording
wait 200ms
expect screen golden/sampler-rec-key.png
wait 300ms
up e4
up rec
wait 300ms
expect ui sampler.page == sound
expect ui sampler.length == 0.59 s               # held 0.5 s, and the screen shot taken meanwhile
