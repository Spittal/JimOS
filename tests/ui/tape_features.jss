# The tape's features through the shell's keys (tape.md T3-T8): every key reaches the tape as on the OP-1.

press tape
down c4                           # a take on track 1, 0:00-0:02
down rec
press play
up rec
wait 2s
press stop                        # the reels run down past the take's end
press stop                        # again: at rest at once
up c4
down stop
press right                       # stop + right: the end of the last take
up stop
expect ui tape.takes == 1
expect ui tape.take == 0:00.0-0:02.0   # the head just after it: still "the take under the head"

# Speed and direction (T3)
turn enc3 3                       # white: the speed, a semitone a detent (the owner)
expect ui tape.speed == +3 st
turn enc3 -20
expect ui tape.speed == -12 st    # an octave down at most
down shift
turn enc3 -1                      # shift + white: fixed steps, as intervals (octave, fifth, fourth)
up shift
expect ui tape.speed == -5 st
down shift
press play                        # shift + play: reverse, rolling
up shift
expect ui tape.dir == reverse
expect ui tape.transport == play
press stop
down stop
press right                       # stop + right: the end of the last take
up stop
expect ui tape.time == 0:02.0
down left                         # rewind, held: eight times
wait 200ms
up left
expect ui tape.time == 0:00.4

# Loops and bars (T5)
press s3                          # 3: loop on, the bar the head is in
expect ui tape.loop == on
expect ui tape.loop_span == 0:00.0-0:02.0
turn enc2 -8                      # green: the loop's end, a 16th a detent
expect ui tape.loop_span == 0:00.0-0:01.0
down shift
turn enc2 2                       # shift + green: its start
up shift
expect ui tape.loop_span == 0:00.2-0:01.0
press s3
expect ui tape.loop == set
down shift
press right                       # shift + right: the next bar line
up shift
expect ui tape.time == 0:02.0

# Takes (T6): split, lift, drop, join
down stop
press left
up stop
turn enc1 3                       # blue, stopped: the tape moves by hand, and coasts
wait 2s
press split
expect ui tape.takes == 2
press lift
expect ui tape.takes == 1
expect ui tape.clip == 1
press drop
expect ui tape.takes == 2
expect ui tape.time == 0:02.0     # the tape moved to the end of what was dropped
down stop
press left
up stop
down shift
press split                       # shift + split: join with the nearest
up shift
expect ui tape.takes == 1
expect screen golden/tape-features.png

# Tricks (T7)
press play
down s4                           # break: held
wait 200ms
expect ui tape.trick == break
up s4
expect ui tape.trick == none
down s6                           # chop
wait 100ms
expect ui tape.trick == chop
up s6
press stop

# Input and erase (T8)
press mic                         # the external input on: heard, and so recorded
expect ui bar.status == mic in
expect log input on
press mic
expect no ui bar.status
press enc4                        # an orange click: bounce (out to in)
expect ui tape.bounce == on
down shift
press tape                        # shift + tape: the multitracks (the owner); its last row arms the erase
up shift
turn enc4 1
expect ui list.selected == erase a track
press enc4                        # then which track
expect ui tape.say == erase: which track? (t1-t4)
press t1
expect ui tape.takes == 0
expect ui tape.say == none
