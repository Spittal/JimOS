boot seed bundled   # TODO: among the bundled set still
# The drum sampler (M5, docs/plans/m5-sampler.md) in drum mode: chosen at run time with a sample from the library,
# cut into 24 parts, a key played and edited (the guide's layout, p.14), cut at the hits on the cut page (E162:
# orange the sensitivity, an orange click applies, a blue click leaves as it was); then sampling itself.
# Run: jimos module test drumsampler. Goldens: golden/drumsampler-*.png, looked at before committing.

store put two_hits.wav samples/two hits.wav      # 0.6 s: two hits, at 0 and 0.3 s
press drum
instrument drum drumsampler samples/two hits.wav
expect ui bar.crumbs == drum / drumsampler
wait 300ms
expect ui drumsampler.length == 0.60 s

press f3                                         # key 1: the first 24th
expect audio active
expect ui drumsampler.key == 1
expect ui drumsampler.in == 0.00 s
expect ui drumsampler.out == 0.02 s
expect screen golden/drumsampler-kit.png
expect visible

press g3                                         # key 3
expect ui drumsampler.key == 3
turn enc3 20                                     # white: its out point later
expect ui drumsampler.out == 0.12 s
turn enc1 -7                                     # blue: pitch
expect ui drumsampler.pitch == -7 st
turn enc4 2                                      # orange: play mode, to loop
expect ui drumsampler.mode == loop
down shift
turn enc4 -10                                    # shift + orange: level
turn enc1 1                                      # shift + blue: backwards
up shift
expect ui drumsampler.level == 80%
expect ui drumsampler.direction == <- back
wait 1s                                          # the zoom (out turned) eased back: another control ended it
expect ui drumsampler.zoom == off
expect ui drumsampler.view == whole
expect screen golden/drumsampler-edited.png

down shift
press enc4                                       # shift + orange click: the cut page
up shift
wait 100ms
expect ui drumsampler.page == cut
expect ui drumsampler.sensitivity == 5
expect ui drumsampler.rise == +6 db
expect ui drumsampler.floor == -18 db
expect ui drumsampler.hits == 2
expect ui drumsampler.apply == orange click
expect ui drumsampler.cancel == blue click
expect screen golden/drumsampler-cut.png
expect visible
press enc4                                       # orange click: apply
wait 100ms
expect ui drumsampler.page == kit
press f3
expect ui drumsampler.in == 0.00 s
expect ui drumsampler.out == 0.29 s              # the first hit, up to the second
press c4                                         # key 8: two hits, so the keys alternate: the second
expect ui drumsampler.key == 8
expect ui drumsampler.in == 0.29 s
expect ui drumsampler.out == 0.60 s

down shift                                       # the cut page again, more sensitive, then left: nothing changes
press enc4
up shift
turn enc4 4
expect ui drumsampler.sensitivity == 9
press c4                                         # a key plays the slice it would get
expect ui drumsampler.page == cut
press enc1                                       # blue click: cancel
wait 100ms
expect ui drumsampler.page == kit
expect ui drumsampler.key == 8
expect ui drumsampler.in == 0.29 s
expect ui drumsampler.out == 0.60 s
press mic                                        # the mic key leaves it too
expect ui drumsampler.page == sampling
press mic
down shift
press enc4
up shift
expect ui drumsampler.sensitivity == 9           # kept
press mic
expect ui drumsampler.page == kit

down help
expect ui help == drum / drumsampler
expect ui hint.0 == blue turn: pitch | shift: direction
expect ui hint.3 == orange turn: play mode | shift: level
expect ui hint.4 == orange click: sample | shift: cut at hits
expect ui hint.9 == 2: envelope | shift: list
up help

# Sampling into the drum sampler (M5; the owner, 2026-12-03: does it work?): a fresh drum sampler, the mic key's
# sampling page, a key held while the input plays two hits, then the recording cut into 24 parts, one per key, each
# playing its own.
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
