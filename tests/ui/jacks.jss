# The jacks (E198, ADR 0017): the platform feeds the core's jacks signal, and its effects act whatever page is showing.
# A cable in the output jack turns the speaker off. A cable into the input jack changes nothing by itself (E281, the
# owner, 2026-12-09: no automatic switch to the line in): the input is the one chosen in the inputs list, whatever it
# is; the input service still says a cable is in (tests/ui/status.jss).

wait 700ms                                     # the setup restored (nothing kept): the mic, the speaker on
jack out                                       # headphones: the speaker off, the input stays the mic
wait 50ms
expect log os: speaker off (a cable in the output jack)

jack in out                                    # a cable into the input jack: the input stays the mic
wait 50ms
expect no log os: input: line in
down shift
press mic
up shift
expect ui list.selected == mic
expect ui list.value == in use
expect no log os: speaker on

turn enc4 1                                    # the line in, chosen by hand
expect ui list.selected == line in
press enc4
wait 50ms
expect log os: input: line in

jack out                                       # the cable pulled: the line in stays the input
wait 50ms
down shift
press mic
up shift
expect ui list.selected == line in
expect ui list.value == in use
press enc1

jack                                           # headphones out: the speaker on again
wait 50ms
expect log os: speaker on
