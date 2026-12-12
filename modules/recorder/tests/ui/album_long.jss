boot seed bundled   # TODO: among the bundled set still
# The album past its memory (M7, ADR 0010; the owner: full-length sides): the recorder's memory is a ring, the
# recording streamed to storage as it grows. Two minutes recorded (the simulator gives the recorder 95 s of memory),
# a note at the very start; once stopped, played from the start: the note comes back from storage, not memory (the
# ring by then holds the last 95 s).

press usb
press t1                       # record
down c4
wait 1500ms
up c4
wait 120000ms
press t3                       # stop
wait 3000ms
expect store album/recording.wav
expect log recording saved
press t3                       # stopped: to the start
wait 1000ms
press t2                       # play
wait 600ms
expect audio active            # the note recorded first, read back from storage
wait 4000ms
expect audio silent
