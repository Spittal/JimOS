# USB MIDI (M7, docs/further-reading/plans/m7-full-hardware.md): notes from outside play what the keyboard plays, at their velocity;
# a note on with velocity 0 is a note off; the keyboard's own notes go out as MIDI (channel 1).

boot seed tests                             # the core's test modules (tests/modules)
press synth
wait 300ms
expect audio silent
midi 90 3c 64                  # middle C on, from outside
wait 200ms
expect audio active
midi 80 3c 00                  # and off
wait 3000ms
expect audio silent
midi 90 40 50                  # E on, then velocity 0: off
wait 200ms
expect audio active
midi 90 40 00
wait 3000ms
expect audio silent
midi 90 3c 64                  # all notes off (control 123)
midi 90 43 64
wait 200ms
midi b0 7b 00
wait 3000ms
expect audio silent

down c4                        # the keyboard's notes go out at velocity 100 (the owner, 2026-12-12; E294 had 127)
up c4
expect midi out 90 3c 64
expect midi out 80 3c 00
