# The first shell (core/os): modes, encoders, help. Run: jimos test, or
#   build/host/platform/sim/jimos-sim --script tests/ui/shell.jss
# Goldens: golden/*.png, made with --update-goldens and looked at before committing.

expect log JimOS
expect ui header.title == jimos
expect ui header.mode == synth
expect ui encoder.blue == 50
expect screen golden/shell-start.png

turn blue 12
turn orange -50
expect ui encoder.blue == 62
expect ui encoder.orange == 0
expect ui status == orange 0
expect screen golden/shell-turned.png

press drum
expect ui header.mode == drum
expect ui encoder.blue == 50          # each mode keeps its own values
press synth
expect ui encoder.blue == 62
press tape
expect ui header.mode == multitrack
expect log mode multitrack

down help
expect ui help == help
expect screen golden/shell-help.png
up help
expect no ui help

turn green 1000                        # clamps
expect ui encoder.green == 100
