# The sampler (M5, docs/plans/m5-sampler.md) in synth mode: chosen at run time with a sample from the library (the
# host fills its memory and loads it, ADR 0009), played and edited; the sampling page from the mic key, and help on
# both pages. Recording itself waits for the host's input delivery (JIM_FLAG_INPUT): tests/test_sampler.c covers it.
# Run: jimos test. Goldens: golden/sampler-*.png, looked at before committing.

store put two_hits.wav samples/two hits.wav      # 0.6 s: two decaying tones, 220 and 330 Hz
instrument synth sampler two hits
expect ui bar.crumbs == synth / sampler
wait 300ms                                       # idle() works out the recording's peaks, a stretch a frame
expect ui sampler.page == sound
expect ui sampler.length == 0.60 s
expect ui sampler.start == 0.00 s
expect ui sampler.end == 0.60 s
expect ui sampler.loop == off
expect screen golden/sampler-sound.png
expect visible

down c4                                          # c4 plays it as recorded
wait 100ms
expect audio active
up c4
wait 400ms
expect audio silent                              # released: 60 ms down

turn enc1 10                                     # blue: the start, 1/128 of it a detent
turn enc2 -40                                    # green: the end
expect ui sampler.start == 0.04 s
expect ui sampler.end == 0.41 s
turn enc3 1                                      # white: loop (a choice the host keeps)
expect ui sampler.loop == loop
turn enc4 -5                                     # orange: tune
expect ui sampler.tune == -5
down c4
wait 1s
expect audio active                              # looping, still going after the region's length
up c4
expect screen golden/sampler-edited.png

down help
expect ui help == synth / sampler
expect ui hint.0 == blue turn: start | shift: start fine
expect screen golden/sampler-help.png
wait 100ms
turn enc4 5                                      # orange scrolls help: the keys
expect ui hint.6 == rec: held + a key: sample
expect screen golden/sampler-help-keys.png
up help

press mic                                        # the sampling page
expect ui sampler.page == sampling
expect ui sampler.status == hold a key to sample
expect ui sampler.time == 0.00 s / 12.00 s
turn enc3 4                                      # white: the threshold
turn enc4 6                                      # orange: the gain
expect ui sampler.threshold == -51 db
expect ui sampler.gain == +6 db
expect screen golden/sampler-sampling.png
expect visible
press mic                                        # back
expect ui sampler.page == sound
