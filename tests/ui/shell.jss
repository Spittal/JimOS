# The first shell (core/os): modes, encoders, help. Run: jimos test, or
#   build/host/platform/sim/jimos-sim --script tests/ui/shell.jss
# Goldens: golden/*.png, made with --update-goldens and looked at before committing.

expect log JimOS
expect ui bar.mode == synth
expect ui bar.crumbs == synth / sub   # breadcrumbs in the bottom bar (the owner, 2026-12-01: no top bar)
expect ui encoder.enc1 == 43         # the synth slot's module (sub): its cutoff starts at 14000 of 32767 (M4.2)
expect ui label.enc1 == cutoff       # its parameters named on the bars
expect ui label.enc2 == resonance
expect ui label.enc4 == detune
expect screen golden/shell-start.png
expect visible                         # nothing under the bezel (the safe area)

turn enc1 12
turn enc4 -50
expect ui encoder.enc1 == 55
expect ui encoder.enc4 == 0
expect screen golden/shell-turned.png

press mixer
expect ui bar.mode == master
expect ui encoder.enc1 == 50          # each mode keeps its own values
expect no ui label.enc1               # the mixer: no module yet (drum mode has the drum: drum.jss, E98)
press synth
expect ui encoder.enc1 == 55
down help
expect ui help == sub                 # the module's own help (M4.2)
expect screen golden/shell-synth-help.png
up help
press tape
expect ui bar.mode == multitrack
expect log mode multitrack
expect ui bar.crumbs == multitrack / tape   # the tape slot's module (tape.md)
press mixer                           # a mode without a module: the shell's own help and values

down help
expect ui help == help
expect screen golden/shell-help.png
expect visible
up help
expect no ui help

turn enc2 1000                        # clamps
expect ui encoder.enc2 == 100
