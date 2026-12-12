# The saved setup decides which module fills a fixed place (the owner, 2026-12-12), part 1 of 5
# (tests/live/places/run.sh). The set here has two modules of each fixed place's kind, the repository's own first
# and a second one after it ("tape two": platform/sim/CMakeLists.txt). A first start, with no setup: the first of each
# kind fills its place. Then the owner chooses the second of each.
press tape
down shift
press tape
up shift
expect ui list.rows == 2
expect ui list.selected == tape
expect ui list.value == in use
turn enc4 1
press enc4
expect ui bar.crumbs == multitrack / tape two

press mixer
down shift
press t1
up shift
expect ui list.selected == mixer
turn enc4 1
press enc4
expect ui bar.crumbs == master / mixer two

down shift
press usb
up shift
expect ui list.selected == recorder
turn enc4 1
press enc4
expect ui bar.crumbs == album / recorder two

down shift
press tempo
up shift
expect ui list.selected == tempo
turn enc4 1
press enc4
expect ui bar.crumbs == tempo / tempo two

press synth
down shift
press mic
up shift
expect ui list.selected == mic
turn enc4 1
press enc4
expect log input: line in
press mic

press synth
down shift
press t2
up shift
expect ui list.selected == voice
turn enc4 1
press enc4
expect ui bar.crumbs == synth / voice two

down shift
press t1
up shift
expect ui list.selected == gears
turn enc4 1
press enc4
expect log source: toad

press drum
down shift
press t2
up shift
expect ui list.selected == envelope
turn enc4 1
press enc4
expect ui bar.crumbs == drum / envelope two

down shift
press t1
up shift
expect ui list.selected == drumsynth
turn enc4 1
press enc4
expect log source: drumsampler

wait 10s
expect log setup saved
