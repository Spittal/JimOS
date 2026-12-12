# Shift + the tape key, from any mode (the owner, 2026-12-03): the multitracks;
# orange scrolls, an orange click uses it (the one in use: back to its page), a blue click goes back.

boot seed tests                             # the core's test modules (tests/modules)
press tape
down shift
press tape
up shift
expect ui bar.crumbs == multitrack / multitracks
expect ui list.selected == reel
expect ui list.rows == 1
expect ui list.value == in use
down help
expect ui help == multitrack / multitracks
expect ui hint.3 == tape: the tape | shift: this list
up help
press enc4
expect ui bar.crumbs == multitrack / reel

# Shift + T1 on the multitrack's page is its own, not the list
down shift
press t1
up shift
expect ui bar.crumbs == multitrack / reel

# The multitrack's help says shift + the tape key opens the list
down help
wait 100ms
expect ui help == multitrack / reel
expect ui hint.1 == shift+tape: multitracks
up help

# From another mode: straight to the list, in tape mode; a blue click goes back to its page
press synth
down shift
press tape
up shift
expect ui bar.crumbs == multitrack / multitracks
press enc1
expect ui bar.crumbs == multitrack / reel
