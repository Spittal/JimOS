# The tape's record level (the owner, 2026-12-03; the stock's): orange is the record level; a meter under the lanes
# shows the live sound after it (-48 to 0 dB); on the tape's page the live sound is heard at that level, as it would
# be recorded (JIM_EVENT_SHOWN), elsewhere in full.

press tape
down c4                     # the keyboard plays in every mode
wait 300ms
expect ui tape.meter == 39
expect ui tape.gain == 0 db       # the record level by the meter (the owner), with its mark on the meter's scale
expect screen golden/tape-level.png
turn enc4 -50               # the record level down: the meter falls with it
wait 300ms
expect ui tape.meter == 27
expect ui tape.gain == -6 db
up c4
