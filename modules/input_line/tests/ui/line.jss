# The line in as a module (E212; the owner, 2026-12-08): the input in use here (the only input here). The mic key: heard,
# its page: a scrolling waveform of what it hears, whether it is monitored and its gain in the top row; gain on white,
# 1 dB a detent (the input's, the core's state). Run: jimos module test input_line. No golden: its page is the mic's
# with another name and route, and what it shows is measured.

wait 700ms
expect log os: input: line in
press mic
expect log os: input on
expect ui bar.crumbs == input / line in
expect ui input.monitor == on
expect ui input.gain == 0 dB
expect ui block.enc3.label == gain
expect no ui block.enc1
expect ui scope == 0                           # silence
turn enc3 -3
wait 50ms
expect ui block.enc3 == -3 dB
expect ui input.gain == -3 dB
input wav two_hits.wav                         # what it hears, on the waveform
wait 900ms
expect ui scope != 0
press synth
expect ui bar.status == line in
press mic
press mic                                      # on its page: off, the page stays
wait 50ms
expect log os: input off
expect ui bar.crumbs == input / line in
expect ui input.monitor == off
down help
expect ui help == input / line in
up help
