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
expect ui bar.crumbs == master / mixer    # ADR 0009: the mixer key's main page is the mixer (T1)
press mixer
expect ui bar.crumbs == master / no effects    # the mixer key again: the master's effects page, empty (E100)
press synth
expect ui encoder.enc1 == 55
down help
expect ui help == synth / sub         # its controls, left to right (ui-kit.md help conventions)
expect ui hint.0 == blue turn: cutoff
expect ui hint.4 == 1: sound          # E104: the T keys along the bottom, as numbers, shift below
expect ui hint.5 == 2: voice          # ADR 0009: sub plays the shared voice
expect ui hint.6 == 3: effects | shift: list
expect ui hint.7 == 4: mods | shift: list
expect no ui help.scroll              # it all fits
expect screen golden/shell-synth-help.png
up help
press tape
expect ui bar.mode == multitrack
expect log mode multitrack
expect ui bar.crumbs == multitrack / tape   # the tape slot's module (tape.md)
press synth                           # the shell's help, over the synth: help shows the module's lines
down help
expect ui help == synth / sub
expect visible
up help
expect no ui help

turn enc2 1000                        # clamps
expect ui encoder.enc2 == 100
