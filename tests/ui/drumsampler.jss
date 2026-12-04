# The drum sampler (M5, docs/plans/m5-sampler.md) in drum mode: chosen at run time with a sample from the library,
# cut into 24 parts, a key played and edited (the guide's layout, p.14), cut at the hits. Recording waits for the
# host's input delivery (JIM_FLAG_INPUT): tests/test_drumsampler.c covers it. Run: jimos test.
# Goldens: golden/drumsampler-*.png, looked at before committing.

store put two_hits.wav samples/two hits.wav      # 0.6 s: two hits, at 0 and 0.3 s
press drum
instrument drum drumsampler two hits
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
expect screen golden/drumsampler-edited.png

down shift
press enc4                                       # shift + orange click: cut at the hits
up shift
wait 100ms
press f3
expect ui drumsampler.in == 0.00 s
expect ui drumsampler.out == 0.29 s              # the first hit, up to the second
press c4                                         # key 8: two hits, so the keys alternate: the second
expect ui drumsampler.key == 8
expect ui drumsampler.in == 0.29 s
expect ui drumsampler.out == 0.60 s

down help
expect ui help == drum / drumsampler
expect screen golden/drumsampler-help.png
wait 100ms
turn enc4 5                                      # orange scrolls help: the keys
expect ui hint.6 == rec: held + a key: sample it
expect screen golden/drumsampler-help-keys.png
up help
