boot seed bundled   # TODO: among the bundled set still
# The drum sampler's cut page (E162; the owner, 2026-12-06): shift + orange click opens it; orange alone turns, the
# sensitivity (1-9; 5 the rule before E162, +6 dB in under 12 ms over -18 dB of the loudest), and the lines show where
# the slices it finds would start; a key plays the slice it would get; an orange click applies, a blue click leaves the
# kit as it was. four_hits.wav: 1 s, a 200 Hz burst falling away over 20 ms at 0, 0.25, 0.5 and 0.75 s, at 0, -9, -21
# and -27 dB. Run: jimos module test drumsampler. Goldens: golden/drumsampler-cut-*.png, looked at before committing.

store put four_hits.wav samples/four hits.wav
press drum
instrument drum drumsampler samples/four hits.wav
wait 300ms
expect ui drumsampler.length == 1.00 s

down shift
press enc4                                       # shift + orange click: the cut page
up shift
wait 100ms
expect ui drumsampler.page == cut
expect ui drumsampler.sensitivity == 5
expect ui drumsampler.hits == 2                  # 0 and -9 dB; -21 and -27 under the floor
turn enc1 5                                      # only orange does anything here
turn enc2 5
turn enc3 5
expect ui drumsampler.page == cut
expect ui drumsampler.sensitivity == 5
turn enc4 -4                                     # the least sensitive: over -6 dB only
expect ui drumsampler.sensitivity == 1
expect ui drumsampler.rise == +12 db
expect ui drumsampler.floor == -6 db
expect ui drumsampler.hits == 1
turn enc4 6
expect ui drumsampler.sensitivity == 7
expect ui drumsampler.hits == 3
turn enc4 9                                      # the most: over -30 dB, all four
expect ui drumsampler.sensitivity == 9
expect ui drumsampler.floor == -30 db
expect ui drumsampler.hits == 4
expect screen golden/drumsampler-cut-9.png
expect visible

press g3                                         # key 3: the third slice, the -21 dB hit
expect audio active
expect ui drumsampler.page == cut

down help
expect ui help == drum / drumsampler
expect ui hint.0 == blue click: cancel
expect ui hint.1 == orange turn: sensitivity
expect ui hint.2 == orange click: apply | shift: cancel
expect ui hint.3 == mic: cancel
up help

press enc1                                       # blue click: cancel, the kit as it was (24 parts)
wait 100ms
expect ui drumsampler.page == kit
press g3
expect ui drumsampler.in == 0.08 s
expect ui drumsampler.out == 0.12 s

down shift
press enc4
up shift
expect ui drumsampler.sensitivity == 9           # kept
press enc4                                       # orange click: apply
wait 100ms
expect ui drumsampler.page == kit
press g3                                         # key 3: the third hit, up to the fourth
expect ui drumsampler.in == 0.49 s
expect ui drumsampler.out == 0.74 s
press d4                                         # key 10: the second hit again (10 % 4)
expect ui drumsampler.in == 0.24 s
press c4                                         # key 8: four hits, so the fourth again
expect ui drumsampler.in == 0.74 s
expect ui drumsampler.out == 1.00 s
