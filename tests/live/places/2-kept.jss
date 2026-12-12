# Part 2 (tests/live/places/run.sh): started again on the same store. Each kind's first module is still first in the
# folder, and every fixed place holds the one the setup names: the owner's choice, not the order.
wait 2s
expect log setup restored
expect no log isn't installed
expect log input: line in
expect no log input: mic
press tape
down shift
press tape
up shift
expect ui list.selected == tape two
expect ui list.value == in use
press enc1

press mixer
down shift
press t1
up shift
expect ui list.selected == mixer two
expect ui list.value == in use
press enc1

down shift
press usb
up shift
expect ui list.selected == recorder two
expect ui list.value == in use
press enc1

down shift
press tempo
up shift
expect ui list.selected == tempo two
expect ui list.value == in use
press enc1

press synth
down shift
press mic
up shift
expect ui list.selected == line in
expect ui list.value == in use
press enc1

press synth
down shift
press t2
up shift
expect ui list.selected == voice two
expect ui list.value == in use
press enc1

down shift
press t1
up shift
expect ui list.selected == toad
expect ui list.value == in use
press enc1

press drum
down shift
press t2
up shift
expect ui list.selected == envelope two
expect ui list.value == in use
press enc1

down shift
press t1
up shift
expect ui list.selected == drumsampler
expect ui list.value == in use
press enc1

# nothing changed: not saved again
wait 8s
expect no log setup saved
