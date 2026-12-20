# The tape's features through the shell's keys (tape.md T3-T8): every key reaches the tape as on the OP-1.

press tape
wait 1s                           # the tape's table is read from the storage first (E303)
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
turn enc3 1                       # shift + white: the next interval from here (octave, fifth, fourth)
up shift
expect ui tape.speed == -7 st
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
expect ui tape.loop_bars == 1                # E351: its length in bars, inside its icon
turn enc2 2                       # green: the loop's end, a bar a detent, on the bar lines (the owner, 2026-12-04)
expect ui tape.loop_span == 0:00.0-0:06.0
expect ui tape.loop_bars == 3
expect screen golden/tape-loop-bars.png
down shift
turn enc2 1                       # shift + green: its start
up shift
expect ui tape.loop_span == 0:02.0-0:06.0
expect ui tape.snap == 2          # the bar it snapped to, its number green for a moment
turn enc2 -9                      # never shorter than a bar
expect ui tape.loop_span == 0:02.0-0:04.0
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
press mic                         # the external input on: heard, and so recorded; its page (E212)
expect ui bar.crumbs == input / feed
expect ui bar.status == feed
expect log input on
press mic                         # on its page: off, the page stays
expect log input off
press tape                        # back to the tape
expect no ui bar.status
press enc4                        # an orange click: bounce (out to in)
expect ui tape.bounce == on
down shift                        # erase: settings -> tape -> "erase tape" (issue #127: shift + stop is undo)
press help
up shift
turn enc4 5
expect ui left.selected == tape
press enc4
turn enc4 3
expect ui right.selected == erase tape: ready
expect ui right.press == erase tape: ready  # white's click shown on an action's row
press enc3                        # white pressed: asked
expect ui right.selected == erase tape: sure?
press enc3                        # and again: the whole tape
expect ui right.selected == erase tape: erased
press tape                        # back to the tape
expect ui tape.takes == 0
expect ui tape.say == none

# Rec held, then a key (the owner, 2026-12-04): the tape starts recording with that note, from any page, and carries
# on after both are let go, until stop.
down synth
up synth
expect ui bar.crumbs == synth / tone
down rec
down c4                             # the synth plays it; the tape records from here
up rec
wait 500ms
up c4
wait 1s
press tape
expect ui tape.transport == rec     # still recording, nothing held
down rec
press e4                            # another key while recording: the same take goes on
up rec
press stop
wait 2s
expect ui tape.transport == stop
expect ui tape.takes == 1
