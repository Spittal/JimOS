# The first shell (core/os): modes, encoders, help. Run: jimos test, or
#   build/host/platform/sim/jimos-sim --script tests/ui/shell.jss
# Goldens: golden/*.png, made with --update-goldens and looked at before committing.

expect log JimOS
expect ui header.title == jimos
expect ui header.mode == synth
expect ui encoder.enc1 == 50
expect screen golden/shell-start.png
expect visible                         # nothing under the bezel (the safe area)

turn enc1 12
turn enc4 -50
expect ui encoder.enc1 == 62
expect ui encoder.enc4 == 0
expect ui status == enc4 0
expect screen golden/shell-turned.png

press drum
expect ui header.mode == drum
expect ui encoder.enc1 == 50          # each mode keeps its own values
press synth
expect ui encoder.enc1 == 62
press tape
expect ui header.mode == multitrack
expect log mode multitrack

down help
expect ui help == help
expect screen golden/shell-help.png
expect visible
up help
expect no ui help

turn enc2 1000                        # clamps
expect ui encoder.enc2 == 100
