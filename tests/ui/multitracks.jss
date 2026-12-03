# Shift + T1 on the tape's page (the owner, 2026-12-03): the multitracks, as shift + T1 chooses the engine in synth
# and drum; orange scrolls, an orange click uses it (the one in use: back to its page), a blue click goes back.

press tape
down shift
press t1
up shift
expect ui bar.crumbs == multitrack / multitracks
expect ui list.selected == tape
expect screen golden/m5-multitracks.png
press enc4
expect ui bar.crumbs == multitrack / tape
