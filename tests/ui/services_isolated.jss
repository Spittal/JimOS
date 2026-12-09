# The transport and screen-set services for isolated modules (ADR 0020, E257, E258). The tempo page as a file the
# owner never granted (another version of it, pushed: tools/mkjmod.py host, platform/sim/CMakeLists.txt) runs isolated
# and holds the isolated table.
# - Its requests (the tempo, the groove) leave its calls in the call's queue; the core takes them after the call,
#   because its file declares "transport", and posts them as that module's: the state every module reads follows, with
#   who asked.
# - "screen-set" is Asked (the owner grants each such capability to a file: E269): a file declaring it that runs
#   isolated isn't given it, and the log says so (the drive's code under a manifest declaring it); pushed again with
#   the grant (`module load PATH grant screen-set`: `jimos module push --grant screen-set`) it is, still isolated.
#   The finder itself is a utility, privileged-only: safe_finder.jss sets the safe area.
# The status utility (pushed privileged, as status.jss does) shows the transport's state on its second page.

wait 700ms
module load build:jmod/org.jimos.status.jmod privileged
module load build:jmod/test/metronome-1.0.1.jmod
expect no log not given
module load build:jmod/test/drive-3.0.0.jmod
wait 200ms
expect log module: replaced org.jimos.metronome (sim), isolated
expect log module: replaced org.jimos.drive (sim), isolated
expect log org.jimos.drive: not given, until the owner grants it: screen-set
expect no log granted to this pushed copy
module load build:jmod/test/drive-3.0.0.jmod grant screen-set
wait 100ms
expect log org.jimos.drive: granted to this pushed copy (push --grant): screen-set

# the tempo page, isolated: blue turns the tempo, through the queue and the reducer
press tempo
wait 200ms
expect ui metronome.groove == none
turn enc1 -30
wait 200ms
expect ui metronome.groove_type == swing 16
turn enc3 30                      # the groove's amount: another request
wait 200ms
expect ui metronome.groove == +60

# what the core's state says now, and who asked: the status utility's second page
down shift
press help
up shift
turn enc4 4
press enc4
expect ui bar.crumbs == settings / utilities
turn enc4 5
expect ui list.selected == status
press enc4
wait 400ms
turn enc4 1
wait 100ms
expect ui status.transport == 90.00 bpm  4/4  stopped      # the tempo the isolated page asked: 120 less 30
expect ui status.song == bar 2 beat 1  rate 1.00  by module 3   # and who asked last: the tempo page, by its `who`
expect ui status.screen == 320x160  safe 0,0,317,147
expect ui status.jimos == 0.1.4  abi 1
expect ui status.module == org.jimos.status  1.1.0
