boot seed bundled   # TODO: among the bundled set still
# The tape and a storage in trouble (E303): the sound never waits for it. A storage that refuses every write: the
# recording goes on in the memory, the screen says so, and once the storage is well again what was recorded is kept.
# A slow storage (a write every 400 ms): the recording goes on and is kept.

press tape
wait 1s
store fail
down c4
down rec
press play
up rec
wait 3s
expect audio active
wait 20s
expect ui tape.say == storage full
expect ui tape.time == 0:23.1     # still recording
expect audio active
press stop
press stop
up c4
expect no store tape/table

store well
wait 3s
expect ui tape.say == none
expect store tape/00/0000
expect store tape/table

store slow 400
down stop
press left
up stop
press t2
down e4
down rec
press play
up rec
wait 30s
expect ui tape.say == none
expect ui tape.time == 0:30.1
expect audio active
press stop
press stop
up e4
store well
wait 5s
expect ui tape.say == none

# Started again: both tracks as they were
module load build:jmod/org.jimos.tape.jmod
wait 1s
expect ui tape.takes == 1
press t1
expect ui tape.takes == 1
down stop
press left
up stop
press play
wait 1s
expect audio active
press stop
press stop
