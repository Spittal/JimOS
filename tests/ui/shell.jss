# The first shell (core/os): modes, encoders, help, on the core's test modules (tests/modules; the set "tests").
# Run: jimos test, or
#   build/host/platform/sim/jimos-sim --script tests/ui/shell.jss
# Goldens: golden/shell-*.png, made with --update-goldens and looked at before committing.
boot seed tests
press synth                                 # the OS starts on the tape (the owner, 2026-12-09)
expect log JimOS
expect ui bar.mode == synth
expect ui bar.crumbs == synth / tone        # breadcrumbs in the bottom bar (the owner, 2026-12-01: no top bar)
expect ui encoder.enc1 == 70                # the synth slot's module: blue its level (M4.2)
expect ui label.enc1 == level               # its parameters named
expect ui label.enc2 == shape
expect ui label.enc4 == drift
expect ui block.enc2 == square              # a choice by its name, a value in the module's words
expect ui block.enc3 == middle
expect screen golden/shell-start.png
expect visible                              # nothing under the bezel (the safe area)
turn enc1 12
turn enc3 -50
turn enc2 1                                 # a choice steps one a detent
expect ui encoder.enc1 == 82
expect ui encoder.enc3 == 0
expect ui block.enc2 == saw
expect ui block.enc3 == down
turn enc4 3                                 # an endless parameter: its detents, no value kept by the host
expect ui block.enc4 == 3
press mixer
expect ui bar.mode == master
expect ui bar.crumbs == master / desk       # ADR 0009: the mixer key's main page is the mixer (T1)
press t3
expect ui bar.crumbs == master / no effects # T3: the master's effects page, empty (effects.jss, E100)
press synth
expect ui encoder.enc1 == 82
down help
expect ui help == synth / tone              # its controls, left to right (ui-kit.md help conventions)
expect ui hint.0 == blue turn: level | shift: width   # a control's shift variant on its line
expect ui hint.3 == orange turn: drift
expect ui hint.5 == 1: sound | shift: list  # E104: the T keys along the bottom, as numbers, shift below
expect ui hint.6 == 2: style | shift: list  # E283: the expression's page; shift: the expressions installed
expect ui hint.7 == 3: effects | shift: list
expect ui hint.8 == 4: mods | shift: list
expect ui help.scroll == 0/1                # the module's note follows: help scrolls (orange), opening at its top
expect screen golden/shell-synth-help.png
up help
press tape
expect ui bar.mode == multitrack
expect log mode multitrack
expect ui bar.crumbs == multitrack / reel   # the tape slot's module
press synth                                 # the shell's help, over the synth: help shows the module's lines
down help
expect ui help == synth / tone
expect visible
up help
expect no ui help
turn enc1 1000                              # clamps
expect ui encoder.enc1 == 100
