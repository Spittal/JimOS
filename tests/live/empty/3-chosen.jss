# Part 3 (tests/live/empty/run.sh): started again. The clock is the one chosen after "none"; the master module's
# place, never chosen again, is empty still.
wait 2s
expect log setup restored
expect no log isn't installed
expect no log source: trim
down shift
press tempo
up shift
expect ui list.selected == tick 2
expect ui list.value == in use
press enc1
press mixer
down shift
press t2
up shift
expect ui list.selected == none
expect ui list.value == in use
press enc1
wait 8s
expect no log setup saved
