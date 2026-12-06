# The first shell (core/os): modes, encoders, help. Run: jimos test, or
#   build/host/platform/sim/jimos-sim --script tests/ui/shell.jss
# Goldens: golden/*.png, made with --update-goldens and looked at before committing.

# Gears draws its own screen (E157); this session reads the synth page's encoder bars: the simple view (settings)
down shift
press help
up shift
turn enc4 1                                 # force simple synth view
turn enc3 1                                 # on
press synth

expect log JimOS
expect ui bar.mode == synth
expect ui bar.crumbs == synth / gears   # breadcrumbs in the bottom bar (the owner, 2026-12-01: no top bar)
expect ui encoder.enc1 == 43         # the synth slot's module (gears, E154): blue its cutoff, 14000 of 32767 (M4.2)
expect ui label.enc1 == cutoff       # its parameters named on the bars
expect ui label.enc2 == resonance
expect ui label.enc4 == sub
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
press t3
expect ui bar.crumbs == master / no effects    # T3: the master's effects page, empty (effects.jss, E100)
press synth
expect ui encoder.enc1 == 55
down help
expect ui help == synth / gears         # its controls, left to right (ui-kit.md help conventions)
expect ui hint.0 == blue turn: cutoff | shift: grind   # a control's shift variant on its line
expect ui hint.3 == orange turn: sub | shift: detune
expect ui hint.6 == 1: sound          # E104: the T keys along the bottom, as numbers, shift below
expect ui hint.7 == 2: voice          # ADR 0009: gears plays the shared voice
expect ui hint.8 == 3: effects | shift: list
expect ui hint.9 == 4: mods | shift: list
expect ui help.scroll == 0/2          # gears' notes follow: help scrolls (orange), opening at its top
expect screen golden/shell-synth-help.png
up help
press tape
expect ui bar.mode == multitrack
expect log mode multitrack
expect ui bar.crumbs == multitrack / tape   # the tape slot's module (tape.md)
press synth                           # the shell's help, over the synth: help shows the module's lines
down help
expect ui help == synth / gears
expect visible
up help
expect no ui help

turn enc2 1000                        # clamps
expect ui encoder.enc2 == 100
