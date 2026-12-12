# The saved setup decides which module fills a fixed place (the owner, 2026-12-12), part 1 of 5
# (tests/live/places/run.sh). The set here has two modules of each fixed place's kind, one first
# and a second one after it ("reel 2": tests/modules/CMakeLists.txt). A first start, with no setup: the first of each
# kind fills its place. Then the owner chooses the second of each.
press tape
down shift
press tape
up shift
expect ui list.rows == 2
expect ui list.selected == reel
expect ui list.value == in use
turn enc4 1
press enc4
expect ui bar.crumbs == multitrack / reel 2

press mixer
down shift
press t1
up shift
expect ui list.selected == desk
turn enc4 1
press enc4
expect ui bar.crumbs == master / desk 2

down shift
press usb
up shift
expect ui list.selected == disc
turn enc4 1
press enc4
expect ui bar.crumbs == album / disc 2

down shift
press tempo
up shift
expect ui list.selected == tick
turn enc4 1
press enc4
expect ui bar.crumbs == tempo / tick 2

press synth
down shift
press mic
up shift
expect ui list.selected == feed
turn enc4 1
press enc4
expect log input: feed 2
press mic

press synth
down shift
press t2
up shift
expect ui list.selected == style
turn enc4 1
press enc4
expect ui bar.crumbs == synth / style 2

down shift
press t1
up shift
expect ui list.selected == tone
turn enc4 1
press enc4
expect log source: tone 2

press drum
down shift
press t2
up shift
expect ui list.selected == drum style
turn enc4 1
press enc4
expect ui bar.crumbs == drum / drum style 2

down shift
press t1
up shift
expect ui list.selected == hit
turn enc4 1
press enc4
expect log source: hit 2

wait 10s
expect log setup saved
