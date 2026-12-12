boot seed bundled   # TODO: among the bundled set still
# The tape's record level (the owner, 2026-12-03; the stock's): orange is the record level; the meter down the lanes'
# right shows the live sound after it (-48 to 0 dB), the level a mark on it and, while turned, its number beside it;
# on the tape's page the live sound is heard at that level, as it would be recorded (JIM_EVENT_SHOWN), elsewhere in
# full.

press tape
wait 1s                           # the tape's table is read from the storage first (E303)
down c4                     # the keyboard plays in every mode
wait 300ms
expect ui tape.meter == 38      # gears' saw at full velocity (E294; 35 at 100)
expect ui tape.gain == 0          # the record level in dB (the owner: the number alone), its mark on the meter's scale
expect screen golden/tape-level.png
turn enc4 -50               # the record level down: the meter falls with it
wait 300ms
expect ui tape.meter == 34
expect ui tape.gain == -6
expect ui tape.gain_shown == yes  # turned: its number by the meter for a second
expect screen golden/tape-level-turned.png
wait 1200ms
expect ui tape.gain_shown == no
up c4
