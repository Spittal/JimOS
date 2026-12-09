# The jacks (E198, ADR 0017): the platform feeds the core's jacks signal, and its effects act whatever page is showing.
# A cable into the input jack makes the line in the input (E212: the input module with JIM_FLAG_INPUT_JACK), if the mic
# was; out again, back to the mic, if the line in still was; a computer's sound, the radio or the library is left
# alone. A cable in the output jack turns the speaker off. Views read the signals and are drawn again when one
# changes: the inputs list, open, follows by itself.

wait 700ms                                     # the setup restored (nothing kept): the mic, the speaker on
jack out                                       # headphones: the speaker off, the input stays the mic
wait 50ms
expect log os: speaker off (a cable in the output jack)
expect no log a cable in the input jack

jack in out                                    # a cable into the input jack: the line in
wait 50ms
expect log os: a cable in the input jack: the line in
expect log os: input: line in
down shift
press mic
up shift
expect ui list.selected == line in
expect ui list.value == in use
expect no log os: speaker on

jack out                                       # pulled with the inputs list open: the mic, the list follows
wait 50ms
expect log os: the input jack empty: the mic
expect log os: input: mic
expect ui list.selected == line in             # the cursor is yours: it stays
expect ui list.value == >                      # "in use" has left the line in...
turn enc4 -1
expect ui list.selected == mic
expect ui list.value == in use                 # ...for the mic

jack                                           # headphones out: the speaker on again
wait 50ms
expect log os: speaker on

turn enc4 4                                    # the library as the input
expect ui list.selected == library
press enc4
wait 50ms
expect log os: input: library
jack in                                        # a cable in: the library stays
wait 50ms
down shift
press mic
up shift
expect ui list.selected == library
expect ui list.value == in use
press enc1

jack                                           # out again; the radio as the input
wait 50ms
down shift
press mic
up shift
turn enc4 -1
expect ui list.selected == fm radio
press enc4
wait 50ms
expect log os: input: fm radio
jack in                                        # a cable in: the radio stays
wait 50ms
down shift
press mic
up shift
expect ui list.selected == fm radio
expect ui list.value == in use
