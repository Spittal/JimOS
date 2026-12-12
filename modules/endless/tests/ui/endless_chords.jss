boot seed bundled   # TODO: among the bundled set still
# Endless's chords (the owner, 2026-12-03: "multiple notes per step by multi pressing and only advancing to the next
# step when all keys are let go"): keys held together while recording are one step; the step moves on when every key
# is up; playing sounds them together.

press seq
expect ui bar.crumbs == sequencer / endless
down shift
down c4                                      # c, e and g together: one step
down e4
down g4
expect ui endless.edit == 1                  # still the first step while keys are held
expect ui endless.state == c4 e4 g4 recording
expect screen golden/endless-chord-held.png
up e4
expect ui endless.edit == 1                  # some keys still held: the same step
down a4                                      # joins it
up c4
up g4
up a4
expect ui endless.edit == 2                  # all up: the next step
expect ui endless.steps == 1/128
press d4                                     # a single note
expect ui endless.steps == 2/128
up shift
expect screen golden/endless-chords.png
down c4                                      # played: the chord, then d
wait 300ms
expect audio active
expect ui endless.state == c4 playing
up c4
