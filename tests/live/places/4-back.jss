# Part 4 (tests/live/places/run.sh): the removed modules are in the folder again. The setup now names the ones that
# filled the places in part 3, so they stay: a module coming back does not take its old place by itself.
wait 2s
expect log setup restored
expect no log isn't installed
press tape
down shift
press tape
up shift
expect ui list.selected == tape
expect ui list.value == in use
press enc1

press mixer
down shift
press t1
up shift
expect ui list.selected == mixer
expect ui list.value == in use
press enc1

down shift
press usb
up shift
expect ui list.selected == recorder
expect ui list.value == in use
press enc1

down shift
press tempo
up shift
expect ui list.selected == tempo
expect ui list.value == in use
press enc1

press synth
down shift
press mic
up shift
expect ui list.selected == mic
expect ui list.value == in use
press enc1

press synth
down shift
press t2
up shift
expect ui list.selected == voice
expect ui list.value == in use
press enc1

down shift
press t1
up shift
expect ui list.selected == gears
expect ui list.value == in use
press enc1

press drum
down shift
press t2
up shift
expect ui list.selected == envelope
expect ui list.value == in use
press enc1

down shift
press t1
up shift
expect ui list.selected == drumsynth
expect ui list.value == in use
press enc1

wait 8s
expect no log setup saved
