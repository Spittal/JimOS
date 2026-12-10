# The radio and input services for an isolated module (ADR 0020, E243, E246): the FM module isolated, as the default set's runs (another
# version of it, pushed: tools/mkjmod.py host, platform/sim/CMakeLists.txt) runs isolated, holding the isolated table.
# Its tune and seek leave its calls as requests in the call's queue; the core takes them after the call, because its
# file declares the capability "radio", and the page follows the service's state as the privileged one's does.
# The simulator's pretend band: stations at 88.1, 90.3, 93.7, 97.7, 101.6 and 106.8 MHz. No golden: radio.jss has the
# page's.

wait 700ms
module load build:jmod/test/input_radio-1.0.1.jmod
wait 200ms
expect log module: replaced org.jimos.input.radio (sim), isolated
down shift
press mic
up shift
turn enc4 3
expect ui list.selected == fm radio
press enc4
wait 200ms
expect log os: input: fm radio
expect ui block.enc1 == 87.50                  # the service's state: where the receiver is
expect ui radio.signal == signal 8 snr 2

# a tune: the request through the call's queue, the receiver tuned, the state back on the page
turn enc1 6
wait 200ms
radio
expect log sim: radio: 88.10 MHz, signal 45, snr 24
expect ui block.enc1 == 88.10
expect ui radio.signal == signal 45 snr 24

# a seek each way
turn enc2 1
wait 100ms
expect ui radio.signal == seeking
wait 400ms
expect ui block.enc1 == 90.30
turn enc2 -1
wait 500ms
expect ui block.enc1 == 88.10

# the band's limits are the service's: the module stops at them
turn enc1 500
wait 200ms
expect ui block.enc1 == 108.00
turn enc1 -900
wait 200ms
expect ui block.enc1 == 64.00

# the input service the same way (E246): the gain asked through the call's queue, the page following the state
turn enc3 3
wait 200ms
expect ui input.gain == +3 dB
expect ui input.monitor == on                  # heard since it was chosen
press mic
wait 100ms
expect ui input.monitor == off
