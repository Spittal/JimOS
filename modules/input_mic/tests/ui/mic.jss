# The mic as a module (E212; the owner, 2026-12-08): the mic key opens the input in use, and works as the sequencer
# key: off, monitoring on and its page; on, from another page, its page; on its page, monitoring off and the page
# stays, its top row saying so. Its page: a scrolling waveform of what it hears, whether it is monitored and its gain
# in the top row; gain on white, 1 dB a detent (the input's, the core's state). The mic is the input here (installed
# first); the list of inputs is the core's (tests/ui/m5_pages.jss). Run: jimos module test input_mic.
# Golden: golden/mic-heard.png, looked at before committing.

wait 700ms
expect log os: input: mic

# off: on, and the mic's page
press mic
expect log os: input on
expect ui bar.crumbs == input / mic
expect ui input.monitor == on
expect ui input.gain == 0 dB
expect ui block.enc3.label == gain
expect ui block.enc3 == 0 dB
expect no ui block.enc1                        # the encoders it doesn't use: empty
expect ui scope == 0                           # silence

# its gain: white, 1 dB a detent, the state's (the top row and the block follow)
turn enc3 6
wait 50ms
expect ui block.enc3 == +6 dB
expect ui input.gain == +6 dB

# what it hears, on the waveform: two decaying tones
input wav two_hits.wav
wait 900ms
expect ui scope == 72                          # the peak shown, in percent of full scale
expect screen golden/mic-heard.png

# on, from another page: just its page, still heard
press synth
expect ui bar.status == mic
press mic
expect ui bar.crumbs == input / mic
expect ui input.monitor == on
expect no log os: input off

# on its page: off, the page stays and says so
press mic
wait 50ms
expect log os: input off
expect ui bar.crumbs == input / mic
expect ui input.monitor == off
expect ui scope == 72                          # the waveform stays
press mic                                      # and on again
wait 50ms
expect ui input.monitor == on

down help                                      # help: gain, then what it is
expect ui help == input / mic
up help
