# One order for modules, everywhere (the owner, 2026-12-12: "should just be alphanumeric and first one in the list
# loads if it's a fresh load. This rule should apply across the board for module types"; ADR 0018; audio.c's
# `listed`). tests/order/run.sh runs this session three times on the same modules, installed in three orders (the
# sets "order-a" and "order-b", and the modules folder with no set), and compares what the screen showed (each `ui`
# line): every list of modules is the same, and so is the module in every fixed place.
# A list is by the name it shows: letters without their case, a number in a name as a number ("tone 2" before
# "tone 10"), two of one name by their ids. A place the setup names nothing for takes its list's first.
wait 500ms
expect no log refused

# the multitracks: reel fills the place
press tape
expect ui bar.crumbs == multitrack / reel
down shift
press tape
up shift
expect ui list.rows == 2
expect ui row.0 == reel
expect ui row.1 == reel 2
expect ui list.selected == reel
expect ui list.value == in use
ui
press enc1

# the mixers
press mixer
down shift
press t1
up shift
expect ui list.rows == 2
expect ui row.0 == desk
expect ui row.1 == desk 2
expect ui list.selected == desk
expect ui list.value == in use
ui
press enc1

# the master modules, after "none": the only one fills the place, as any place's first
down shift
press t2
up shift
expect ui list.rows == 2
expect ui row.0 == none
expect ui row.1 == trim
expect ui list.selected == trim
expect ui list.value == in use
ui
press enc1

# the recorders
down shift
press usb
up shift
expect ui list.rows == 2
expect ui row.0 == disc
expect ui row.1 == disc 2
expect ui list.selected == disc
expect ui list.value == in use
ui
press enc1

# the clocks, after "none"
down shift
press tempo
up shift
expect ui list.rows == 3
expect ui row.1 == tick
expect ui row.2 == tick 2
expect ui list.selected == tick
expect ui list.value == in use
ui
press enc1

# the inputs
press synth
down shift
press mic
up shift
expect ui list.rows == 3
expect ui row.0 == feed
expect ui row.1 == feed 2
expect ui row.2 == feed 3
expect ui list.selected == feed
expect ui list.value == in use
ui
press enc1
expect log input: feed

# the synth channel: its expressions, its engines (a number in a name counts as a number)
press synth
expect ui bar.crumbs == synth / tone
down shift
press t2
up shift
expect ui list.rows == 2
expect ui row.0 == style
expect ui row.1 == style 2
expect ui list.selected == style
expect ui list.value == in use
ui
press enc1
down shift
press t1
up shift
expect ui list.rows == 3
expect ui row.0 == tone
expect ui row.1 == tone 2
expect ui row.2 == tone 10
expect ui list.selected == tone
expect ui list.value == in use
ui
press enc1

# the sound browser's instruments column: the same three, the same way
down shift
press s1
up shift
expect ui left.rows == 3
expect ui left.0 == tone
expect ui left.1 == tone 2
expect ui left.2 == tone 10
expect ui left.selected == tone
ui
press enc1

# the effects a chain may add: two of one name (by their ids), then a capital that changes nothing, then the number
down shift
press t3
up shift
press enc4
expect ui right.rows == 4
expect ui right.0 == gain
expect ui right.1 == gain
expect ui right.2 == Gain 1b
expect ui right.3 == gain 2
ui
press enc1

# the modulators
down shift
press t4
up shift
press enc4
expect ui right.rows == 1
expect ui right.0 == ramp
ui
press enc1

# the sequencers
down shift
press seq
up shift
expect ui list.rows == 1
expect ui row.0 == octave
ui
press enc1

# the drum channel
press drum
expect ui bar.crumbs == drum / hit
down shift
press t2
up shift
expect ui list.rows == 2
expect ui row.0 == drum style
expect ui row.1 == drum style 2
expect ui list.selected == drum style
expect ui list.value == in use
ui
press enc1
down shift
press t1
up shift
expect ui list.rows == 2
expect ui row.0 == hit
expect ui row.1 == hit 2
expect ui list.selected == hit
expect ui list.value == in use
ui
press enc1

# the utilities
down shift
press help
up shift
turn enc4 4
press enc4
expect ui list.rows == 2
expect ui row.0 == card
expect ui row.1 == count
ui
