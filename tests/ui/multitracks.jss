# Shift + the tape key, from any mode (the owner, 2026-12-03: shift + T1 is the tape's track 5): the multitracks;
# orange scrolls, an orange click uses it (the one in use: back to its page), a blue click goes back.

press tape
down shift
press tape
up shift
expect ui bar.crumbs == multitrack / multitracks
expect ui list.selected == tape
expect screen golden/m5-multitracks.png
down help
expect ui help == multitrack / multitracks
expect ui hint.3 == tape: the tape | shift: this list
up help
press enc4
expect ui bar.crumbs == multitrack / tape

# Shift + T1 on the tape's page is the tape's own (track 5), not the list
down shift
press t1
up shift
expect ui bar.crumbs == multitrack / tape

# The tape's help says shift + the tape key opens the list
down help
wait 100ms
expect ui help == multitrack / tape
turn enc4 20
wait 100ms
expect ui hint.20 == shift+tape: multitracks
up help

# From another mode: straight to the list, in tape mode; a blue click goes back to the tape
press synth
down shift
press tape
up shift
expect ui bar.crumbs == multitrack / multitracks
press enc1
expect ui bar.crumbs == multitrack / tape
