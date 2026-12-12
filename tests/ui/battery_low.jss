# The battery running low (E83): a page for 10 s, then standby (black, notes released, keys ignored).

boot seed tests                             # the core's test modules (tests/modules)
down c4
wait 200ms
battery 3 low
wait 1100ms
expect ui help == battery low
expect ui bar.mode == battery
expect log battery low: standby in 10 s
expect visible
expect screen golden/battery-low.png
wait 10s
expect ui standby == battery low
expect no ui help
expect log battery low: standby
wait 3s
expect audio silent
