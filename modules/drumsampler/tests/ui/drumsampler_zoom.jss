boot seed bundled   # TODO: among the bundled set still
# The drum sampler's waveform zooms while an in or out point is turned (E162; the owner, 2026-12-06): a coarse turn
# shows the key's part filling 70% of the width, a fine one (shift) max(part / 16, 10 ms) around the point, drawn from the
# samples where a column is under 256 frames; 1.5 s without such a turn (or another control, another key) and it eases
# back to the whole. Run: jimos module test drumsampler. Goldens: golden/drumsampler-zoom-*.png, looked at before committing.

store put two_hits.wav samples/two hits.wav      # 0.6 s: two hits, at 0 and 0.3 s
press drum
instrument drum drumsampler samples/two hits.wav
wait 300ms
press f4                                         # key 13: 0.30-0.32 s, the second hit's start
expect ui drumsampler.zoom == off
expect ui drumsampler.view == whole

turn enc2 -4                                     # green: in, earlier
expect ui drumsampler.zoom == coarse
wait 500ms
expect ui drumsampler.in == 0.29 s
expect ui drumsampler.view == 0.28 s - 0.33 s
expect screen golden/drumsampler-zoom-coarse.png
expect visible

down shift
turn enc3 3                                      # shift + white: out, fine
up shift
expect ui drumsampler.zoom == fine
wait 700ms
expect ui drumsampler.view == 0.32 s - 0.33 s
expect screen golden/drumsampler-zoom-fine.png
down shift
turn enc3 -6                                     # six fine steps back: the out point moves, the view following it
up shift
wait 50ms
expect ui drumsampler.out == 0.32 s
expect ui drumsampler.view == 0.31 s - 0.32 s

wait 2s                                          # 1.5 s without a turn: the whole again
expect ui drumsampler.zoom == off
expect ui drumsampler.view == whole

turn enc3 5                                      # white: out, coarse
expect ui drumsampler.zoom == coarse
wait 500ms
expect ui drumsampler.zoom == coarse
press d4                                         # another key: the zoom ends
wait 1s
expect ui drumsampler.zoom == off
expect ui drumsampler.view == whole
