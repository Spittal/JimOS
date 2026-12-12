boot seed bundled   # TODO: among the bundled set still
# The sampler (M5, docs/plans/m5-sampler.md) in synth mode: chosen at run time with a sample from the library (the
# host fills its memory and loads it, ADR 0009), played and edited; the sampling page from the mic key, and help on
# both pages; then sampling itself (the capability "input": the platform's input, monitored or not).
# Run: jimos module test sampler. Goldens: golden/sampler-*.png, looked at before committing.

down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
store put two_hits.wav samples/two hits.wav      # 0.6 s: two decaying tones, 220 and 330 Hz
instrument synth sampler samples/two hits.wav
expect ui bar.crumbs == synth / sampler
wait 300ms                                       # idle() works out the recording's peaks, a stretch a frame
expect ui sampler.page == sound
expect ui sampler.length == 0.60 s
expect ui sampler.start == 0.00 s
expect ui sampler.end == 0.60 s
expect ui sampler.loop == off
expect screen golden/sampler-sound.png
expect visible

press t2                                         # T2: the sampler plays the shared voice, its envelope and play mode
expect ui bar.crumbs == synth / voice
expect ui voice.layer == envelope
expect ui voice.release == 1.7 s
expect screen golden/sampler-voice.png
turn enc4 -100                                   # orange: the release, down to its shortest
expect ui voice.release == 5.0 ms
press t1
expect ui bar.crumbs == synth / sampler

down c4                                          # c4 plays it as recorded
wait 100ms
expect audio active
up c4
wait 400ms
expect audio silent                              # released: T2's release, 5 ms

turn enc1 10                                     # blue: the start, 1/128 of it a detent
turn enc2 -40                                    # green: the end
expect ui sampler.start == 0.04 s
expect ui sampler.end == 0.41 s
expect ui sampler.zoom == coarse                 # the auto-zoom: the region at 70 % of the width
wait 500ms                                       # eased in
expect ui sampler.view == 0.00 s - 0.52 s
expect screen golden/sampler-zoom.png
down shift
turn enc2 -3                                     # shift + green: the end, fine
up shift
expect ui sampler.zoom == fine                   # a window of max(region / 16, 10 ms) centred on the end
wait 800ms
expect ui sampler.view == 0.40 s - 0.42 s
expect screen golden/sampler-zoom-fine.png
expect visible
wait 1s                                          # 1.5 s after the last turn: back to the whole recording
expect ui sampler.zoom == off
wait 700ms
expect ui sampler.view == whole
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
expect ui hint.1 == green turn: end | shift: end fine
expect ui hint.2 == white turn: loop | shift: loop start
expect ui hint.3 == orange turn: tune | shift: fine tune
expect ui hint.4 == orange click: sample | shift: reverse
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

# Sampling into the sampler (M5, ADR 0009: an instrument declaring "input" hears the platform's input, monitored or
# not): a fresh sampler, the mic key's sampling page, a key held while the input plays two tones, then the recording
# played.
down synth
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
