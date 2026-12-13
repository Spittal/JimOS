# A place the owner emptied stays empty (the owner, 2026-12-12; live.c's 'P' record and jim_live_emptied; modules.c's
# apply_defaults), part 1 of 3 (tests/live/empty/run.sh), on the set "order-a": two clocks and a master module among
# its modules. A first start, with no setup: the places are fresh loads, so each takes its list's first. Then the
# owner chooses "none" for the two places whose lists have it: the clock and the master module.
wait 500ms
down shift
press tempo
up shift
expect ui list.rows == 3
expect ui list.selected == tick
expect ui list.value == in use
turn enc4 -1
expect ui list.selected == none
press enc4
expect ui empty == no clock

press mixer
down shift
press t2
up shift
expect ui list.selected == trim
expect ui list.value == in use
turn enc4 -1
expect ui list.selected == none
press enc4
expect ui empty == no master

wait 10s
expect log setup saved
