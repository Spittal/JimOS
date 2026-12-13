# Privileged or isolated is what a module file's manifest declares (ADR 0019 as amended 2026-12-09, SAFETY.md S10;
# E276): "privileged": true and it runs as JimOS's own code does, otherwise isolated, however the file arrives. Nobody
# grants it: there is no question on the unit, and the grants file of before (system/privileged) is neither read nor
# written; one a unit still holds is left as it is. On the core's test modules (tests/modules):
# - A file that doesn't declare it runs isolated: card, a utility with its own screen (E288: its state is its own
#   memory while its page is open), whose page works.
# - A file that declares it runs privileged: card's and gain's code, each under a manifest that declares it without
#   needing to (tools/mkjmod.py warns when it builds such a file; the unit runs it as it says). The same page, the
#   same widgets.
# - No kind needs privileges (E285: the multitrack, the mixer, the recorder; E288: the utilities), so nothing is
#   refused for not declaring them.
# Run: jimos test.
boot seed tests
wait 700ms
store put data/placeholder.raw system/privileged      # a file an older JimOS left: any bytes
wait 100ms
expect log module: loaded test.card (disk), isolated
down shift
press help
up shift
turn enc4 4
press enc4                       # the utilities, by name: card first
expect ui list.selected == card
press enc4
expect ui card == shown
turn enc1 3
expect ui card.turns == 3
press enc1                       # back to the list
module load build:jmod/test/test.card-9.0.0.jmod
wait 100ms
expect log module: replaced test.card (sim), privileged
press enc4
expect ui card == shown
turn enc1 3
expect ui card.turns == 3
press enc1
expect no log needs "privileged": true in its module.json
module load build:jmod/test/test.gain-4.0.0.jmod
wait 100ms
expect log module: replaced test.gain (sim), privileged
# the set the session started with: isolated, every kind
expect log module: loaded test.tone (disk), isolated
expect log module: loaded test.hit (disk), isolated
expect log module: loaded test.style (disk), isolated
expect log module: loaded test.octave (disk), isolated
expect log module: loaded test.ramp (disk), isolated
expect log module: loaded test.feed (disk), isolated
expect log module: loaded test.reel (disk), isolated
expect log module: loaded test.desk (disk), isolated
expect log module: loaded test.disc (disk), isolated
expect log module: loaded test.count (disk), isolated
expect log module: loaded test.tick (disk), isolated
# nothing asks, nothing is granted, the old file is as it was
expect no ui privileges
expect no log asks for privileges
expect no log granted
expect store system/privileged
