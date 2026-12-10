# The midi service (ADR 0020, E313): what arrives over USB MIDI reaches a module that declares "midi", and what it
# asks to send goes out. wheel (modules/wheel) is the example: a master secondary with no process(), a page only. As
# a file it loads isolated, so everything here goes the isolated way: its requests through its call's exchange.
# The core still plays the notes itself, and a pitch bend bends them. Run: jimos test. Golden:
# golden/midi-service-wheel.png, looked at.

store put build:jmod/org.jimos.wheel.jmod modules/org.jimos.wheel.jmod
wait 1500ms
expect log module: loaded org.jimos.wheel (disk), isolated
press mixer
down shift
press t2                                         # shift + T2: the master secondaries installed
up shift
turn enc4 1
expect ui list.selected == wheel
press enc4
expect ui bar.crumbs == secondary / wheel
expect ui block.enc1.label == wheel
expect ui block.enc1 == 0

# A controller from outside: the mod wheel (controller 1), on any channel; others leave it alone
midi b0 01 40
wait 200ms
expect ui block.enc1 == 64
midi b5 01 7f                                    # channel 6
wait 200ms
expect ui block.enc1 == 127
midi b0 07 10                                    # the volume: not the wheel
midi c0 05                                       # a program change, a channel pressure, the clock: delivered, not its
midi d0 30
midi f8
wait 200ms
expect ui block.enc1 == 127
expect screen golden/midi-service-wheel.png
expect no midi out                               # reading sends nothing

# Turned, it goes out as controller 1 on channel 1; clicked, middle C on, and off a quarter of a second later
turn enc1 -27
wait 200ms
expect ui block.enc1 == 100
expect midi out b0 01 64
expect no midi out
press enc1
wait 100ms
expect midi out 90 3c 64
expect no midi out
wait 400ms
expect midi out 80 3c 00
expect no midi out

# Help: its parameter and its tap by name
down help
expect ui hint.0 == blue turn: wheel
up help

# The core plays what arrives as before, whatever a module reads: a note, bent, and off
press synth
midi 90 3c 64
wait 200ms
expect audio active
midi e0 00 7f                                    # a pitch bend, to the top
wait 200ms
expect audio active
midi e0 00 40                                    # and back to the centre
midi 80 3c 40                                    # the note off, with a release velocity
wait 3000ms
expect audio silent
down c4                                          # the keys still go out, and nothing of the module's is mixed in
up c4
expect midi out 90 3c 7f
expect midi out 80 3c 00
expect no midi out

# Its file removed: the page gone, and MIDI plays on
store rm modules/org.jimos.wheel.jmod
wait 1500ms
expect log unloaded org.jimos.wheel: its file is gone
midi 90 3c 64
wait 200ms
expect audio active
midi 80 3c 00
