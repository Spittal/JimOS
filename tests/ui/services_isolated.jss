# The transport and screen-set services for isolated modules (ADR 0020, E257, E258), on the core's test modules
# (tests/modules). The clock's page (tick, another version of its file pushed: tools/mkjmod.py host) runs isolated, as
# the set's does, and holds the isolated table.
# - Its requests (the tempo) leave its calls in the call's queue; the core takes them after the call, because its
#   file declares "transport", and posts them as that module's: the state every module reads follows, and the page
#   shows what the state has.
# - "screen-set" is given to a file that declares it, isolated or not (E276; gain's code under a manifest declaring
#   it): the core's limit on the request is the protection (tests/test_services.c).
# Run: jimos test.
boot seed tests
wait 700ms
module load build:jmod/test/test.tick-1.0.1.jmod
expect no log not given
module load build:jmod/test/test.gain-3.0.0.jmod
wait 200ms
expect log module: replaced test.tick (sim), isolated
expect log module: replaced test.gain (sim), isolated
expect no log not given
# the clock's page, isolated: blue asks for the tempo, through the queue and the reducer; it shows the state's
press tempo
wait 200ms
expect ui bar.crumbs == tempo / tick
expect ui encoder.enc1 == 120.0
turn enc1 -30
wait 200ms
expect ui encoder.enc1 == 90.0                # the tempo the isolated page asked: 120 less 30
turn enc1 5
wait 200ms
expect ui encoder.enc1 == 95.0
# the multitrack reads the same state: started from the clock's page, it rolls
press play
wait 200ms
press tape
expect ui reel.state == rolling
press stop
