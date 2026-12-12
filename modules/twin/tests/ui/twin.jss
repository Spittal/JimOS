boot seed bundled   # TODO: among the bundled set still
# Twin (E344): two pattern sequencers played from the keyboard. The left half (f3-e4) picks sequencer a's 12 patterns,
# the right half (f4-e5) b's; both play on the clock. Held keys play while held; latch (orange) keeps them; a key picks
# the pattern edited; shift + keys record steps into it, shift + the encoders edit the step under the cursor.

press synth
down shift
press seq                                    # the sequencers: endless, arp, twin
up shift
turn enc4 2
press enc4
expect ui bar.crumbs == sequencer / twin
expect ui twin.a == -
expect ui twin.b == -
expect ui twin.edit == a1                    # a1 is edited until a key picks another
expect ui twin.step == 1/16
expect screen golden/twin.png

# Held: a1 (f3) and b3 (g4) together, each while its key is down
down f3
down g4
wait 400ms
expect ui twin.a == a1
expect ui twin.b == b3
expect ui twin.edit == b3                    # the last key picked
expect audio active
expect screen golden/twin-playing.png
down a4                                      # b5 held over b3: it takes over
wait 300ms
expect ui twin.b == b5
up a4                                        # back to b3, still held
wait 300ms
expect ui twin.b == b3
up g4
up f3
wait 300ms
expect ui twin.a == -
expect ui twin.b == -

# Latch: a key starts its pattern, the same key stops it, white's click stops them all
turn enc4 1
expect ui twin.latch == on
press a3                                     # a5 (the 5th key of the left half)
press c5                                     # b8
wait 300ms
expect ui twin.a == a5
expect ui twin.b == b8
press a3
wait 300ms
expect ui twin.a == -
expect ui twin.b == b8
press enc3                                   # all off
wait 300ms
expect ui twin.b == -
turn enc4 -1
expect ui twin.latch == off

# Recording: d4 picks a10; shift + blue shortens it to one step; shift + keys write c4, e4, g4, then > a rest
press d4
expect ui twin.edit == a10
down shift
turn enc1 -20
expect ui twin.length == 1
press c4
press e4
press g4
press right
expect ui twin.length == 4
expect ui twin.cursor == 5
expect screen golden/twin-shift.png          # the shift layer: the edited pattern and step
press left                                   # shift + <: the rest removed
expect ui twin.length == 3
up shift
press left                                   # the cursor back to g4
press left
expect ui twin.cursor == 2
expect ui twin.note == e4
down shift
turn enc3 1                                  # e4 -> f4
turn enc4 1                                  # 3/4 -> full
turn enc2 -5                                 # softer
expect ui twin.note == f4
expect ui twin.gate == full
expect ui twin.velocity == 107
press enc3                                   # shift + white's click: a rest
expect ui twin.note == rest
press enc3                                   # and a note again
expect ui twin.note == f4
up shift
down d4                                      # played: c4 f4 g4
wait 500ms
expect ui twin.a == a10
expect screen golden/twin-recorded.png
up d4
