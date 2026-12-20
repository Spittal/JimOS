# The undo and the sounds (issue #127; the owner, 2026-12-20): a channel's steps leave the history when its sound
# changes, so a turn made on one sound is never undone onto another. Sound 1 is tone at level 70; sound 2 tone's
# "soft" preset, level 30 (tests/modules/tone.c).
boot seed tests
press synth
expect ui encoder.enc1 == 70
turn enc1 5                                 # sound 1: a step
expect ui encoder.enc1 == 75
wait 1s
press s2                                    # sound 1's step leaves
expect ui encoder.enc1 == 30
turn enc1 5                                 # sound 2: a step
expect ui encoder.enc1 == 35
wait 1s
press s1                                    # sound 2's leaves
expect ui encoder.enc1 == 75
down shift
press stop
up shift
expect ui popup.label == nothing to undo
expect ui encoder.enc1 == 75                # sound 1 as it was
press s2
expect ui encoder.enc1 == 35                # sound 2 as it was

# Another engine loaded into the same sound (the browser): the steps of the one it replaced leave too, and a tap
# takes back the step before them (counted once they are gone, not before)
press drum
expect ui label.enc1 == level
turn enc1 2                                 # the drum's: a step
wait 1s
press synth
turn enc1 2                                 # tone's (sound 2): a step
wait 1s
down shift                                  # the browser on sound 2 (on its preset): the sound stays 2
press s2
up shift
press enc1                                  # blue: back to the engines
turn enc4 1
expect ui left.selected == tone 2
press enc4                                  # tone 2 loaded in tone's place
expect log loaded tone 2 / init
press enc1
press enc1
down shift
press stop
up shift
expect ui popup.label == hit: level
