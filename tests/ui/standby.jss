# The power switch off while USB powers the unit (E73, E74): standby. Held notes are released, the screen goes
# black, keys do nothing, no screensaver; switched on again, the OS carries on where it was.

boot seed tests                             # the core's test modules (tests/modules)
press drum
down c4
wait 200ms
expect audio active
switch off
expect ui standby == power switch off
expect no ui bar.mode
expect log power switch off: standby
wait 3s
expect audio silent          # c4 was released
press synth                  # ignored
wait 60s
expect ui standby            # no screensaver
expect no ui screensaver
expect screen golden/standby.png
switch on
expect no ui standby
expect ui bar.mode == drum
expect log power switch on
press synth
expect ui bar.mode == synth
