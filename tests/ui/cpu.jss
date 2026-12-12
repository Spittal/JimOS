# The audio's load in the bottom bar (the owner, 2026-12-03: "show CPU load maybe as a bar in the bottom near battery,
# going red when it's getting crazy"): a small bar left of the battery, filled to the load over the last second, dim,
# yellow from 60%, red from 80% (where the core refuses to add an effect). Where nothing measures it (the simulator,
# but for its "cpu" command) there is no meter. Run: jimos test. Goldens: golden/cpu-*.png.

boot seed tests                             # the core's test modules (tests/modules)
down synth                                  # the OS starts on tape (the owner, 2026-12-09): this session's synth page
up synth
battery 94
wait 1100ms
expect no ui bar.cpu                        # nothing measured: no meter
cpu 120
wait 1100ms                                 # the meter follows the load once a second
expect ui bar.cpu == 12%
expect ui bar.battery == 94%
expect visible
expect screen golden/cpu-low.png
cpu 650
wait 1100ms
expect ui bar.cpu == 65%                    # busy: yellow
cpu 850
wait 1100ms
expect ui bar.cpu == 85%                    # red: too much
expect screen golden/cpu-high.png
down shift                                  # at this load the core adds no effect
press t3
up shift
press enc4
press enc4
expect ui bar.status == can't add gain
expect log refused: over budget
cpu none
wait 1100ms
expect no ui bar.cpu
