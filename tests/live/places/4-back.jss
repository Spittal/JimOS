# Part 4 (tests/live/places/run.sh): the removed modules are in the folder again. The setup now names the ones that
# filled the places in part 3, so they stay: a module coming back does not take its old place by itself.
wait 2s
expect log setup restored
expect no log isn't installed
press tape
down shift
press tape
up shift
expect ui list.selected == reel
expect ui list.value == in use
press enc1

press mixer
down shift
press t1
up shift
expect ui list.selected == desk
expect ui list.value == in use
press enc1

down shift
press usb
up shift
expect ui list.selected == disc
expect ui list.value == in use
press enc1

down shift
press tempo
up shift
expect ui list.selected == tick
expect ui list.value == in use
press enc1

press synth
down shift
press mic
up shift
expect ui list.selected == feed
expect ui list.value == in use
press enc1

press synth
down shift
press t2
up shift
expect ui list.selected == style
expect ui list.value == in use
press enc1

down shift
press t1
up shift
expect ui list.selected == tone
expect ui list.value == in use
press enc1

press drum
down shift
press t2
up shift
expect ui list.selected == drum style
expect ui list.value == in use
press enc1

down shift
press t1
up shift
expect ui list.selected == hit
expect ui list.value == in use
press enc1

wait 8s
expect no log setup saved
