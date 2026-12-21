# The FM radio as an input (E212; the owner, 2026-12-08): the input in use, heard, its page. Blue tunes
# anywhere in 64.00-108.00 MHz, 100 kHz a detent, shift + blue 10 kHz; green seeks the next station (right up, left
# down); white the input's gain. The receiver is the core's (ADR 0012): the module asks, and the page shows what the
# receiver reports (the frequency, the signal, "seeking"). The simulator's pretend band: stations at 88.1, 90.3, 93.7,
# 97.7, 101.6 and 106.8 MHz; a tune lands at once, a seek takes 300 ms. Run: jimos module test input_radio. Goldens: golden/radio-*.png, looked at.

wait 700ms
expect log os: input: fm radio               # the radio is the input here (the only input here)
press mic                                      # heard, its page
wait 200ms
expect ui bar.crumbs == input / fm radio
expect ui input.monitor == on
expect ui block.enc1.label == tuning
expect ui block.enc1 == 87.50                  # where tuning starts (the receiver there, off any station)
expect ui radio.signal == signal 8 snr 2
expect ui block.enc2.label == seek
expect ui block.enc3.label == gain

# blue: 100 kHz a detent, onto a station
turn enc1 6
wait 200ms
radio
expect log sim: radio: 88.10 MHz, signal 45, snr 24
expect ui block.enc1 == 88.10
expect ui radio.signal == signal 45 snr 24
expect screen golden/radio-tuned.png

# shift + blue: 10 kHz a detent
down shift
expect ui block.shift.enc1.label == fine tuning
turn enc1 -3
up shift
wait 200ms
expect ui block.enc1 == 88.07
expect ui radio.signal == signal 8 snr 2

# green: seek up, busy for a while, then the next station
turn enc2 1
wait 100ms
expect ui radio.signal == seeking
expect ui block.enc2 == seeking
expect screen golden/radio-seeking.png
wait 400ms
radio
expect log sim: radio: 88.10 MHz, signal 45, snr 24
expect ui block.enc1 == 88.10
turn enc2 1                                    # again: 90.3
wait 500ms
expect ui block.enc1 == 90.30
turn enc2 -1                                   # and down: back to 88.1
wait 500ms
expect ui block.enc1 == 88.10

# tuning counts from where the receiver is now
turn enc1 1
wait 200ms
expect ui block.enc1 == 88.20

# the band's ends
turn enc1 -300
wait 200ms
expect ui block.enc1 == 64.00
turn enc1 500
wait 200ms
expect ui block.enc1 == 108.00

# the mic key on its page: not heard, the page stays
press mic
wait 50ms
expect ui input.monitor == off
expect ui bar.crumbs == input / fm radio

down help
expect ui help == input / fm radio
expect ui hint.0 == blue turn: tuning | shift: fine tuning
expect ui hint.1 == green turn: seek
expect ui hint.2 == white turn: gain
expect ui hint.3 == the fm receiver, 64 to 108 mhz
up help

# white: the input's gain, asked of the input service (E246)
turn enc3 3
wait 200ms
expect ui input.gain == +3 dB

# all of it isolated (ADR 0020, E243): its file declares "radio" and "input", and its tune, seek and
# gain left its calls as requests the core took after each call
expect log module: loaded org.jimos.input.radio (disk), isolated

# Issue #66: the de-emphasis, a setting (settings -> fm radio): 75 us (the Americas, the receiver's own) until 50 us
# (Europe, Asia, Australia) is chosen. The core's: handed to the receiver at once, and kept in the setup ('R', then
# the mode's 'W'; 50 is the byte "2").
down shift
press help
up shift
turn enc4 5
expect ui left.selected == fm radio
press enc4
expect ui right.selected == de-emphasis: 75 us
turn enc3 -1
wait 100ms
expect log radio: de-emphasis 50 us
expect log sim: radio: de-emphasis 50 us
expect ui right.selected == de-emphasis: 50 us
wait 8s
expect log setup saved
expect store live/setup holds R2W
turn enc3 1
wait 100ms
expect log radio: de-emphasis 75 us
expect ui right.selected == de-emphasis: 75 us
